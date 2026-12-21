// Hosts the unmodified openui3ds.3dsx in Azahar (WebAssembly, via GAEMBOY 3DS Web's worker) and
// shows it on a 3D model of the handheld. The emulator draws both screens into one hidden canvas;
// this page cuts out each screen, maps it onto the model's screen meshes, turns clicks on the model
// into touches and button presses, and builds the stereoscopic view from the app's two eye images.
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';

const $ = (id) => document.getElementById(id);

// ---------------------------------------------------------------- emulator

// Offsets into the frontend's SharedState struct (gaemboy3ds_web.cpp).
const OFF = {
  status: 0, throttle: 20, buttons: 24, pointerX: 28, pointerY: 32, pointerDown: 36,
  analogLX: 40, analogLY: 44, framesTotal: 48, audioRingPtr: 340, audioRingFrames: 344,
};
const STATE_SIZE = 360;

// libretro joypad ids.
const BUTTON = { b: 0, y: 1, select: 2, start: 3, up: 4, down: 5, left: 6, right: 7, a: 8, x: 9, l: 10, r: 11, home: 14 };
const KEYS = {
  KeyA: 'a', KeyB: 'b', KeyX: 'x', KeyY: 'y', KeyL: 'l', KeyR: 'r',
  ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right',
  Enter: 'start', ShiftLeft: 'select', ShiftRight: 'select', KeyH: 'home',
};

// The app renders in side-by-side stereo. At SCALE s each eye's 400x240 top screen comes out
// at 400s x 240s with its 320x240 touch screen centred below, and the core centres that
// 800s x 480s frame vertically in an 800s x 960s canvas. The core's resolution factor is 2s
// because side-by-side halves the horizontal resolution.
// Firefox can't keep up with the full-size stereo frame, so it gets the 3DS's native
// resolution. ?scale=1..3 overrides.
const SCALE = Number(new URLSearchParams(location.search).get('scale')) || (/Firefox\//.test(navigator.userAgent) ? 1 : 3);
const FRAME = { w: 800 * SCALE, h: 960 * SCALE };
const EYE_W = 400 * SCALE;
const TOP = { x: 0, y: 240 * SCALE, w: 400 * SCALE, h: 240 * SCALE };
const BOTTOM = { x: 40 * SCALE, y: 480 * SCALE, w: 320 * SCALE, h: 240 * SCALE };
const ARGS = [`--opt=citra_resolution_factor=${2 * SCALE}`, '--opt=citra_render_3d=side-by-side-full', '--opt=citra_factor_3d=100'];

let worker = null;
let memory = null;
let base = 0;
let audioCtx = null;
let audioNode = null;
let bootError = null;

const i32 = () => new Int32Array(memory.buffer);
const readI = (k) => Atomics.load(i32(), (base + OFF[k]) >> 2);
const writeI = (k, v) => Atomics.store(i32(), (base + OFF[k]) >> 2, v);
const running = () => memory && readI('status') === 2;

const romRequest = fetch('openui3ds.3dsx')
  .then((r) => { if (!r.ok) throw new Error(`HTTP ${r.status}`); return r.blob(); })
  .then((blob) => new File([blob], 'openui3ds.3dsx'));

// The emulator has no network. web/build.sh saves the photos the demos link to, and they go on
// the emulator's SD card, where the app looks for an offline copy of an image before downloading it.
const offlineRequest = fetch('offline/index.json')
  .then((r) => (r.ok ? r.json() : []))
  .then((names) => Promise.all(names.map(async (name) => {
    const r = await fetch(`offline/${encodeURIComponent(name)}`);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    return { path: `3ds/openui3ds/offline/${name}`, data: new Uint8Array(await r.arrayBuffer()) };
  })))
  .catch((err) => { console.warn('Demo photos unavailable:', err); return []; });

function unsupportedReason() {
  if (!window.crossOriginIsolated) return 'This page needs cross-origin isolation. Reload once; if it persists, try desktop Chrome.';
  if (!HTMLCanvasElement.prototype.transferControlToOffscreen) return 'This browser has no OffscreenCanvas. Try desktop Chrome, Edge or Safari 17+.';
  return null;
}


let bootText = 'Starting the emulator…';
function bootMessage(text, error = false) {
  bootText = text;
  if (error) bootError = text;
}

async function bootEmulator() {
  const reason = unsupportedReason();
  if (reason) { bootMessage(reason, true); return; }
  bootMessage('Loading the emulator (11 MB of WebAssembly)…');
  let file;
  try { file = await romRequest; } catch (err) { bootMessage(`Could not load openui3ds.3dsx: ${err.message}`, true); return; }

  const screen = $('screen');
  screen.width = FRAME.w;
  screen.height = FRAME.h;
  const offscreen = screen.transferControlToOffscreen();
  worker = new Worker('./gaemboy3ds-worker.js', { type: 'module' });
  worker.onerror = (e) => bootMessage(`The emulator stopped: ${e.message || 'unknown error'}`, true);
  worker.onmessage = ({ data }) => {
    if (data.type === 'logs') for (const line of data.lines) console.log('[emulator]', line);
    if (data.type === 'error') bootMessage(`The emulator failed to start: ${data.message.split('\n')[0]}`, true);
    if (data.type !== 'ready') return;
    if (data.stateSize !== STATE_SIZE) { bootMessage('Emulator build mismatch.', true); return; }
    memory = data.memory;
    base = data.state;
    writeI('throttle', 1);
    worker.postMessage({ type: 'set-speed', value: 1 });
    initAudio();
    bootMessage('Starting openui3ds.3dsx…');
  };
  const sdFiles = await offlineRequest;
  worker.postMessage({ type: 'boot', file, sdFiles, extraArgs: ARGS, managedCache: true, canvas: offscreen }, [offscreen]);
}

async function startAudio() {
  try {
    audioCtx = new AudioContext({ latencyHint: 'interactive' });
    await audioCtx.audioWorklet.addModule('./gaemboy3ds-audio.js');
    audioNode = new AudioWorkletNode(audioCtx, 'gaemboy3ds-audio', { outputChannelCount: [2] });
    audioNode.connect(audioCtx.destination);
    initAudio();
  } catch { audioCtx = null; }
}

function initAudio() {
  if (!audioNode || !memory) return;
  audioNode.port.postMessage({
    type: 'init', buffer: memory.buffer, state: base, srcRate: 32728,
    ringPtr: readI('audioRingPtr'), ringFrames: readI('audioRingFrames'),
  });
  audioCtx.resume();
}

// ---------------------------------------------------------------- screens

const topCanvas = Object.assign(document.createElement('canvas'), { width: TOP.w, height: TOP.h });
const bottomCanvas = Object.assign(document.createElement('canvas'), { width: BOTTOM.w, height: BOTTOM.h });
const topCtx = topCanvas.getContext('2d');
let mode3d = 'anaglyph';
let depth = 0;          // 3D slider, 0..1
let lastFrame = -1;

// What the top screen shows until the app's first frame.
function drawBootScreen(now) {
  const c = topCtx;
  c.save();
  c.scale(TOP.w / 1200, TOP.w / 1200);   // laid out for a 1200x720 screen
  c.globalCompositeOperation = 'source-over';
  const g = c.createRadialGradient(600, 300, 50, 600, 360, 700);
  g.addColorStop(0, '#132033');
  g.addColorStop(1, '#05070b');
  c.fillStyle = g;
  c.fillRect(0, 0, 1200, 720);
  c.textAlign = 'center';
  c.fillStyle = '#e8ecf4';
  c.font = '700 84px ui-sans-serif, -apple-system, "Segoe UI", sans-serif';
  c.fillText('OpenUI 3DS', 600, 330);
  c.fillStyle = bootError ? '#fca5a5' : '#8b93a7';
  c.font = '500 34px ui-sans-serif, -apple-system, "Segoe UI", sans-serif';
  wrap(c, bootText, 600, 470, 1000, 44);
  if (!bootError) {
    c.fillStyle = '#ffffff1a';
    c.fillRect(380, 385, 440, 8);
    const t = (now / 1200) % 1;
    const x = 380 + (t * 1.4 - 0.4) * 440;
    const grad = c.createLinearGradient(x, 0, x + 180, 0);
    grad.addColorStop(0, '#38bdf800');
    grad.addColorStop(0.5, '#38bdf8');
    grad.addColorStop(1, '#38bdf800');
    c.fillStyle = grad;
    const x0 = Math.max(380, x), x1 = Math.min(820, x + 180);
    if (x1 > x0) c.fillRect(x0, 385, x1 - x0, 8);
  }
  c.restore();
}

function wrap(c, text, x, y, maxW, lh) {
  let line = '';
  for (const word of text.split(' ')) {
    const next = line ? `${line} ${word}` : word;
    if (c.measureText(next).width > maxW && line) { c.fillText(line, x, y); line = word; y += lh; } else line = next;
  }
  c.fillText(line, x, y);
}

// ---------------------------------------------------------------- input state

const held = new Map();   // button name -> set of sources holding it
const stick = { x: 0, y: 0, gx: 0, gy: 0 };
let wheelY = 0;
let wheelUntil = 0;
let padMask = 0;

// A click can be shorter than one emulated frame; hold every press for at least MIN_PRESS ms.
const MIN_PRESS = 70;
const pressedAt = new Map();
function press(name, source, down) {
  if (!(name in BUTTON)) return;
  if (down) pressedAt.set(source, performance.now());
  else if (pressedAt.has(source)) {
    const wait = MIN_PRESS - (performance.now() - pressedAt.get(source));
    pressedAt.delete(source);
    if (wait > 0) { setTimeout(() => press(name, source, false), wait); return; }
  }
  const sources = held.get(name) || new Set();
  if (down) sources.add(source); else sources.delete(source);
  held.set(name, sources);
  document.querySelectorAll(`kbd[data-key="${name}"]`).forEach((el) => el.classList.toggle('pressed', sources.size > 0));
}
const isDown = (name) => (held.get(name)?.size || 0) > 0 || ((padMask >> BUTTON[name]) & 1) === 1;

function gamepadState() {
  const pads = navigator.getGamepads ? navigator.getGamepads() : [];
  const pad = [...pads].find(Boolean);
  if (!pad) return { mask: 0, x: 0, y: 0 };
  // Standard mapping, by position: bottom = B, right = A, left = Y, top = X.
  const map = { 0: 'b', 1: 'a', 2: 'y', 3: 'x', 4: 'l', 5: 'r', 8: 'select', 9: 'start', 12: 'up', 13: 'down', 14: 'left', 15: 'right', 16: 'home' };
  let mask = 0;
  for (const [i, name] of Object.entries(map)) if (pad.buttons[i]?.pressed) mask |= 1 << BUTTON[name];
  const dz = (v) => (Math.abs(v) < 0.15 ? 0 : v);
  return { mask, x: dz(pad.axes[0] || 0), y: dz(pad.axes[1] || 0) };
}

const wheel = (now) => (now < wheelUntil ? wheelY : 0);
function writeInput(now) {
  const pad = gamepadState();
  padMask = pad.mask;
  stick.gx = pad.x;
  stick.gy = pad.y;
  if (!running()) return;
  let mask = pad.mask;
  for (const [name, sources] of held) if (sources.size) mask |= 1 << BUTTON[name];
  const clamp = (v) => Math.max(-1, Math.min(1, v));
  const active = !document.hidden;
  writeI('buttons', active ? mask : 0);
  writeI('analogLX', active ? Math.round(clamp(stick.x || pad.x) * 0x7fff) : 0);
  writeI('analogLY', active ? Math.round(clamp(stick.y || wheel(now) || pad.y) * 0x7fff) : 0);
}

addEventListener('keydown', (e) => {
  if (e.metaKey || e.ctrlKey || e.altKey) return;
  const name = KEYS[e.code];
  if (!name) return;
  e.preventDefault();
  if (!opened) { powerOn(); return; }
  press(name, `key:${e.code}`, true);
});
addEventListener('keyup', (e) => { const name = KEYS[e.code]; if (name) press(name, `key:${e.code}`, false); });
addEventListener('blur', () => {
  for (const name of held.keys()) held.set(name, new Set());
  document.querySelectorAll('kbd.pressed').forEach((el) => { if (el.dataset.key !== '3d') el.classList.remove('pressed'); });
});

document.querySelectorAll('kbd[data-key]').forEach((el) => {
  const name = el.dataset.key;
  if (!(name in BUTTON)) return;
  el.classList.add('clickable');
  const up = (e) => press(name, `kbd:${e.pointerId}`, false);
  el.addEventListener('pointerdown', (e) => {
    if (!opened) { powerOn(); return; }
    el.setPointerCapture(e.pointerId);
    press(name, `kbd:${e.pointerId}`, true);
  });
  el.addEventListener('pointerup', up);
  el.addEventListener('pointercancel', up);
});

// ---------------------------------------------------------------- the handheld

const gl = $('gl');
const renderer = new THREE.WebGLRenderer({ canvas: gl, antialias: true, alpha: true });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
renderer.toneMapping = THREE.NeutralToneMapping;
renderer.toneMappingExposure = 1.0;

const scene = new THREE.Scene();
scene.environment = studioEnvironment();

// A blue studio like the one in the demo video: a dark sweep and a few soft boxes, which is all
// the glossy shell and the screen glass have to reflect.
function studioEnvironment() {
  const env = new THREE.Scene();
  env.add(new THREE.Mesh(new THREE.SphereGeometry(50, 32, 16), new THREE.MeshBasicMaterial({ color: 0x0d2a66, side: THREE.BackSide })));
  const box = (w, h, color, intensity, position) => {
    const m = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({ color: new THREE.Color(color).multiplyScalar(intensity), side: THREE.DoubleSide }));
    m.position.set(...position);
    m.lookAt(0, 0, 0);
    env.add(m);
  };
  box(40, 18, 0xffffff, 2.2, [0, 40, 8]);      // overhead
  box(10, 30, 0xdbeaff, 1.6, [-38, 12, 18]);   // left strip
  box(10, 30, 0xdbeaff, 1.2, [38, 12, 18]);    // right strip
  box(30, 8, 0x8fbaff, 0.9, [0, 6, -40]);      // card behind, rakes the lid
  box(60, 20, 0x2f7ad9, 0.6, [0, -10, 40]);    // blue bounce from the sweep in front
  const pmrem = new THREE.PMREMGenerator(renderer);
  const texture = pmrem.fromScene(env, 0.02).texture;
  pmrem.dispose();
  return texture;
}

const camera = new THREE.PerspectiveCamera(18, 1, 1, 600);
const controls = new OrbitControls(camera, gl);
controls.enableDamping = true;
controls.dampingFactor = 0.08;
controls.enablePan = false;
controls.zoomSpeed = 0.4;
controls.rotateSpeed = 0.55;
controls.minPolarAngle = THREE.MathUtils.degToRad(22);
controls.maxPolarAngle = THREE.MathUtils.degToRad(82);
controls.minAzimuthAngle = THREE.MathUtils.degToRad(-55);
controls.maxAzimuthAngle = THREE.MathUtils.degToRad(55);
controls.enabled = false;

const key = new THREE.DirectionalLight(0xffffff, 1.6);
key.position.set(-18, 40, 26);
scene.add(key);
const rim = new THREE.DirectionalLight(0x9cc8ff, 0.8);
rim.position.set(20, 18, -30);
scene.add(rim);

// Soft contact shadow under the handheld.
const ground = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshBasicMaterial({
  alphaMap: shadowTexture(), transparent: true, depthWrite: false, color: 0x041233, opacity: 0.7,
}));
ground.rotation.x = -Math.PI / 2;
scene.add(ground);
function shadowTexture() {
  const c = Object.assign(document.createElement('canvas'), { width: 256, height: 256 });
  const x = c.getContext('2d');
  const g = x.createRadialGradient(128, 128, 0, 128, 128, 128);
  g.addColorStop(0, '#fff');
  g.addColorStop(0.55, '#888');
  g.addColorStop(1, '#000');
  x.fillStyle = g;
  x.fillRect(0, 0, 256, 256);
  return new THREE.CanvasTexture(c);
}

function screenTexture(canvas) {
  const t = new THREE.CanvasTexture(canvas);
  t.colorSpace = THREE.SRGBColorSpace;
  t.flipY = false;   // glTF UVs put v = 0 at the top of the image
  t.anisotropy = renderer.capabilities.getMaxAnisotropy();
  return t;
}
const topTex = screenTexture(topCanvas);         // the boot screen, until the first frame
const bottomTex = screenTexture(bottomCanvas);    // blank: the touch screen stays dark until then
// The emulator's whole stereo frame, uploaded once per emulated frame. Each screen's shader
// crops its own part, and the top screen mixes the two eyes for red/cyan glasses.
const frameTex = screenTexture($('screen'));
frameTex.generateMipmaps = false;
frameTex.minFilter = THREE.LinearFilter;

function screenMaterial(tex) {
  const m = new THREE.MeshPhysicalMaterial({
    color: 0x000000, emissive: 0xffffff, emissiveMap: tex, roughness: 0.06, metalness: 0,
    envMapIntensity: 0.12, toneMapped: false,
  });
  // crop: x, y, w, h of the screen within the texture; eyeShift: offset to the right eye.
  m.userData.uniforms = {
    crop: { value: new THREE.Vector4(0, 0, 1, 1) }, eyeShift: { value: 0 }, anaglyph: { value: 0 },
  };
  m.onBeforeCompile = (shader) => {
    Object.assign(shader.uniforms, m.userData.uniforms);
    shader.fragmentShader = 'uniform vec4 crop;\nuniform float eyeShift;\nuniform float anaglyph;\n' +
      shader.fragmentShader.replace('#include <emissivemap_fragment>', `
        vec2 cropUv = crop.xy + vEmissiveMapUv * crop.zw;
        vec3 left = texture2D(emissiveMap, cropUv).rgb;
        vec3 right = texture2D(emissiveMap, cropUv + vec2(eyeShift, 0.0)).rgb;
        totalEmissiveRadiance *= mix(left, vec3(left.r, right.g, right.b), anaglyph);`);
  };
  return m;
}

// Points a screen at its crop of the emulator frame.
function showFrame(mesh, area, eyeX = 0, anaglyph = 0) {
  const m = mesh.material;
  m.emissiveMap = frameTex;
  m.userData.uniforms.crop.value.set((area.x + eyeX) / FRAME.w, area.y / FRAME.h, area.w / FRAME.w, area.h / FRAME.h);
  m.userData.uniforms.eyeShift.value = EYE_W / FRAME.w;
  m.userData.uniforms.anaglyph.value = anaglyph;
}

// Moving parts. Rest positions are captured when the model loads.
const parts = {};
const hitTargets = [];   // meshes that answer the pointer, each with userData.role
let hinge = null;
let dpadPivot = null;
let padMesh = null;
let padCenter = null;
let sliderParts = [];
let screenTop = null;
let screenBottom = null;
let powerLed = null;
const LID_OPEN = 125;
const SLIDER_TRAVEL = 0.81;   // cm: how far the 3D slider's knob moves along the lid edge
const PRESS_DEPTH = 0.07;     // cm

const PRESS_PARTS = {
  a: ['Button_A', 'Label_A'], b: ['Button_B', 'Label_B'], x: ['Button_X', 'Label_X'], y: ['Button_Y', 'Label_Y'],
  l: ['Shoulder_L', 'Label_Shoulder_L', 'Icon_Shoulder_L'], r: ['Shoulder_R', 'Label_Shoulder_R', 'Icon_Shoulder_R'],
};
const LABEL_BUTTONS = { select: 'Label_SELECT', home: 'Label_HOME', start: 'Label_START' };

function tag(object, role) {
  object.traverse((o) => { if (o.isMesh) { o.userData.role = role; hitTargets.push(o); } });
}

const loaded = new GLTFLoader().loadAsync('assets/handheld.glb').then((gltf) => {
  const model = gltf.scene;
  model.traverse((o) => {
    if (!o.isMesh) return;
    const name = o.material?.name;
    if (name === 'Screen Top') { screenTop = o; o.material = screenMaterial(topTex); }
    if (name === 'Screen Bottom') { screenBottom = o; o.material = screenMaterial(bottomTex); }
  });
  if (screenBottom) { screenBottom.userData.role = 'touch'; hitTargets.push(screenBottom); }
  hinge = model.getObjectByName('Hinge');
  const byName = (n) => model.getObjectByName(n);
  const rest = (o) => { o.userData.rest = o.position.clone(); return o; };

  for (const [btn, names] of Object.entries(PRESS_PARTS)) {
    parts[btn] = names.map(byName).filter(Boolean).map(rest);
    if (parts[btn][0]) tag(parts[btn][0], btn);
  }
  for (const [btn, n] of Object.entries(LABEL_BUTTONS)) {
    const label = byName(n);
    if (!label) continue;
    label.traverse((o) => { if (o.isMesh) o.material = o.material.clone(); });
    parts[btn] = [label];
    // The printed SELECT / HOME / START legends are small: give each a larger invisible pad.
    const box = new THREE.Box3().setFromObject(label);
    const size = box.getSize(new THREE.Vector3());
    const pad = new THREE.Mesh(new THREE.BoxGeometry(size.x + 0.5, 0.2, size.z + 0.6), new THREE.MeshBasicMaterial({ visible: false }));
    box.getCenter(pad.position);
    model.add(pad);
    tag(pad, btn);
  }

  // D-pad: tilt the whole cross about its centre.
  const dpad = byName('D_Pad');
  const dbox = new THREE.Box3().setFromObject(dpad);
  dpadPivot = new THREE.Object3D();
  dbox.getCenter(dpadPivot.position);
  dpadPivot.position.y = dbox.min.y;
  model.add(dpadPivot);
  for (const n of ['D_Pad', 'D_Pad_Mark_0', 'D_Pad_Mark_1', 'D_Pad_Mark_2', 'D_Pad_Mark_3']) {
    const o = byName(n);
    if (o) dpadPivot.attach(o);
  }
  tag(dpad, 'dpad');

  padMesh = rest(byName('Circle_Pad'));
  const pbox = new THREE.Box3().setFromObject(padMesh);
  padCenter = pbox.getCenter(new THREE.Vector3());
  padCenter.y = pbox.max.y;
  tag(padMesh, 'pad');

  sliderParts = ['Slider_3D_0', 'Slider_3D_1', 'Slider_3D_Core'].map(byName).filter(Boolean).map(rest);
  for (const n of ['Slider_3D_0', 'Slider_3D_1', 'Slider_3D_Core', 'Slider_Slot']) if (byName(n)) tag(byName(n), 'slider');

  powerLed = byName('LED_Power');
  powerLed?.traverse((o) => {
    if (!o.isMesh) return;
    o.material = o.material.clone();
    o.userData.on = o.material.emissive.clone();
    o.userData.onIntensity = o.material.emissiveIntensity;
    o.material.emissive.set(0x000000);
  });

  scene.add(model);
  const bounds = new THREE.Box3().setFromObject(model);
  const size = bounds.getSize(new THREE.Vector3());
  const center = bounds.getCenter(new THREE.Vector3());
  ground.position.set(center.x, bounds.min.y + 0.01, center.z);
  ground.scale.set(size.x * 1.35, size.z * 1.6, 1);
  return model;
});

const setLid = (deg) => { if (hinge) hinge.rotation.x = -THREE.MathUtils.degToRad(deg); };

// Camera: orbit about the middle of the open handheld.
const TARGET = new THREE.Vector3(0, 3.2, -1.2);
function orbit(azDeg, elDeg, dist) {
  const a = THREE.MathUtils.degToRad(azDeg);
  const e = THREE.MathUtils.degToRad(elDeg);
  return new THREE.Vector3(Math.sin(a) * Math.cos(e), Math.sin(e), Math.cos(a) * Math.cos(e)).multiplyScalar(dist).add(TARGET);
}
function viewDistance() {
  const wide = innerWidth > 1180;
  const aspect = gl.clientWidth / gl.clientHeight;
  const half = Math.tan(THREE.MathUtils.degToRad(camera.fov / 2));
  const needW = wide ? 15.2 / (1 - 680 / innerWidth) : 16.5;
  return Math.max(17.5 / (2 * half), needW / (2 * half * aspect));
}
const CLOSED_VIEW = { az: -30, el: 24, zoom: 0.95 };
const OPEN_VIEW = { az: 0, el: 38, zoom: 1 };

let opened = false;
let openStart = 0;

function resize() {
  const w = gl.clientWidth, h = gl.clientHeight;
  renderer.setSize(w, h, false);
  camera.aspect = w / h;
  camera.updateProjectionMatrix();
  if (!opened) {
    camera.position.copy(orbit(CLOSED_VIEW.az, CLOSED_VIEW.el, viewDistance() * CLOSED_VIEW.zoom));
    camera.lookAt(TARGET);
  }
  controls.minDistance = viewDistance() * 0.55;
  controls.maxDistance = viewDistance() * 1.3;
}
addEventListener('resize', resize);
resize();
controls.target.copy(TARGET);

// ---------------------------------------------------------------- opening

async function powerOn() {
  if (opened) return;
  opened = true;
  document.body.classList.remove('closed');
  document.body.classList.add('open');
  const btn = $('power-on');
  btn.blur();
  setTimeout(() => { btn.hidden = true; }, 600);
  startAudio();
  await loaded;
  openStart = performance.now();
}
$('power-on').addEventListener('click', powerOn);

const easeInOut = (t) => (t < 0.5 ? 4 * t * t * t : 1 - (-2 * t + 2) ** 3 / 2);
const easeOut = (t) => 1 - (1 - t) ** 3;
function animateOpening(now) {
  if (!openStart) return;
  const t = Math.min(1, (now - openStart) / 1900);
  setLid(LID_OPEN * easeOut(Math.min(1, t * 1.15)));
  const from = orbit(CLOSED_VIEW.az, CLOSED_VIEW.el, viewDistance() * CLOSED_VIEW.zoom);
  const to = orbit(OPEN_VIEW.az, OPEN_VIEW.el, viewDistance() * OPEN_VIEW.zoom);
  camera.position.lerpVectors(from, to, easeInOut(t));
  camera.lookAt(TARGET);
  if (powerLed && t > 0.35) {
    powerLed.traverse((o) => { if (o.isMesh) { o.material.emissive.copy(o.userData.on); o.material.emissiveIntensity = o.userData.onIntensity; } });
  }
  // Start the emulator once the lid is open: its start-up can stall the page's WebGL for a
  // moment (Firefox compiles the emulated GPU's shaders in the same GPU process).
  if (t >= 1) { openStart = 0; controls.enabled = true; bootEmulator(); }
}

// ---------------------------------------------------------------- pointer on the model

const raycaster = new THREE.Raycaster();
const ndc = new THREE.Vector2();
function aim(e) {
  const r = gl.getBoundingClientRect();
  ndc.set(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
  raycaster.setFromCamera(ndc, camera);
}
function hit(e) {
  aim(e);
  return raycaster.intersectObjects(hitTargets, false)[0] || null;
}

let drag = null;   // the part the pointer is holding: { role, id, btn }
function touchAt(uv, down) {
  if (!running() || !uv) return;
  const x = (BOTTOM.x + uv.x * BOTTOM.w) / FRAME.w;
  const y = (BOTTOM.y + uv.y * BOTTOM.h) / FRAME.h;
  writeI('pointerX', Math.round((x * 2 - 1) * 0x7fff));
  writeI('pointerY', Math.round((y * 2 - 1) * 0x7fff));
  if (down !== undefined) writeI('pointerDown', down ? 1 : 0);
}

const deckPlane = new THREE.Plane();
const tmp = new THREE.Vector3();
function padFromRay() {
  deckPlane.setFromNormalAndCoplanarPoint(new THREE.Vector3(0, 1, 0), padCenter);
  if (!raycaster.ray.intersectPlane(deckPlane, tmp)) return;
  let dx = (tmp.x - padCenter.x) / 0.9;
  let dy = (tmp.z - padCenter.z) / 0.9;
  const len = Math.hypot(dx, dy);
  if (len > 1) { dx /= len; dy /= len; }
  stick.x = dx;
  stick.y = dy;
}

function sliderFromPointer(e) {
  // Where the pointer falls along the knob's on-screen path sets the depth.
  const knob = sliderParts[0];
  const ends = [0, SLIDER_TRAVEL].map((offset) => {
    const saved = knob.position.z;
    knob.position.z = knob.userData.rest.z + offset;
    knob.updateMatrixWorld();
    const p = new THREE.Box3().setFromObject(knob).getCenter(new THREE.Vector3()).project(camera);
    knob.position.z = saved;
    knob.updateMatrixWorld();
    return p;
  });
  const r = gl.getBoundingClientRect();
  const px = ((e.clientX - r.left) / r.width) * 2 - 1, py = -((e.clientY - r.top) / r.height) * 2 + 1;
  const dx = ends[1].x - ends[0].x, dy = ends[1].y - ends[0].y;
  setDepth(((px - ends[0].x) * dx + (py - ends[0].y) * dy) / (dx * dx + dy * dy || 1));
}

function dpadDirection(point) {
  const local = dpadPivot.worldToLocal(point.clone());
  return Math.abs(local.x) > Math.abs(local.z) ? (local.x > 0 ? 'right' : 'left') : (local.z > 0 ? 'down' : 'up');
}

// Runs before OrbitControls' own listener, so a press on a part never starts an orbit.
gl.parentElement.addEventListener('pointerdown', (e) => {
  if (e.target !== gl) return;
  if (!opened) { powerOn(); e.stopPropagation(); return; }
  if (openStart) { e.stopPropagation(); return; }
  const h = hit(e);
  if (!h) return;
  const role = h.object.userData.role;
  controls.enabled = false;
  gl.setPointerCapture(e.pointerId);
  drag = { role, id: e.pointerId };
  if (role === 'touch') { touchedAt = performance.now(); touchAt(h.uv, true); }
  else if (role === 'pad') padFromRay();
  else if (role === 'slider') sliderFromPointer(e);
  else {
    drag.btn = role === 'dpad' ? dpadDirection(h.point) : role;
    press(drag.btn, `ptr:${e.pointerId}`, true);
  }
}, { capture: true });

gl.addEventListener('pointermove', (e) => {
  if (!drag) {
    if (!opened) { gl.style.cursor = 'pointer'; return; }
    if (openStart) return;
    const role = hit(e)?.object.userData.role;
    gl.style.cursor = role === 'touch' ? 'crosshair' : role === 'slider' ? 'ns-resize' : role ? 'pointer' : 'grab';
    return;
  }
  if (e.pointerId !== drag.id) return;
  if (drag.role === 'touch') {
    aim(e);
    const h = raycaster.intersectObject(screenBottom, false)[0];
    if (h) touchAt(h.uv);
  } else if (drag.role === 'pad') {
    aim(e);
    padFromRay();
  } else if (drag.role === 'slider') {
    sliderFromPointer(e);
  }
});

let touchedAt = 0;
function endDrag(e) {
  if (!drag || e.pointerId !== drag.id) return;
  if (drag.role === 'touch') {
    setTimeout(() => { if (running() && drag?.role !== 'touch') writeI('pointerDown', 0); }, Math.max(0, MIN_PRESS - (performance.now() - touchedAt)));
  }
  if (drag.role === 'pad') { stick.x = 0; stick.y = 0; }
  if (drag.btn) press(drag.btn, `ptr:${e.pointerId}`, false);
  drag = null;
  controls.enabled = true;
}
gl.addEventListener('pointerup', endDrag);
gl.addEventListener('pointercancel', endDrag);

// Scrolling over the top screen tilts the Circle Pad, which the app uses to scroll.
gl.parentElement.addEventListener('wheel', (e) => {
  if (!opened || !screenTop || e.target !== gl) return;
  aim(e);
  if (!raycaster.intersectObject(screenTop, false).length) return;
  e.preventDefault();
  e.stopPropagation();
  wheelY = Math.sign(e.deltaY) * Math.min(1, 0.35 + Math.abs(e.deltaY) / 120);
  wheelUntil = performance.now() + 90;
}, { passive: false, capture: true });

// 3D depth.
function setDepth(value) {
  depth = Math.max(0, Math.min(1, value));
  const on = depth >= 0.05;
  document.body.classList.toggle('stereo', on);
  $('mode3d').classList.toggle('off', !on);
  $('depth-toggle')?.classList.toggle('pressed', on);
}
document.querySelectorAll('#mode3d button').forEach((b) => b.addEventListener('click', () => {
  mode3d = b.dataset.mode;
  document.querySelectorAll('#mode3d button').forEach((x) => x.classList.toggle('on', x === b));
}));
$('depth-toggle')?.addEventListener('click', () => { if (opened) setDepth(depth >= 0.05 ? 0 : 1); });

// ---------------------------------------------------------------- the parts follow the input

const approach = (from, to, k) => from + (to - from) * k;
function animateParts(now) {
  for (const [btn, meshes] of Object.entries(parts)) {
    const on = isDown(btn);
    if (btn in LABEL_BUTTONS) {
      meshes[0].traverse((o) => { if (o.isMesh) o.material.emissive.setScalar(on ? 0.7 : 0); });
      continue;
    }
    for (const m of meshes) m.position.y = approach(m.position.y, m.userData.rest.y - (on ? PRESS_DEPTH : 0), 0.5);
  }
  if (dpadPivot) {
    dpadPivot.rotation.x = approach(dpadPivot.rotation.x, isDown('up') ? -0.1 : isDown('down') ? 0.1 : 0, 0.5);
    dpadPivot.rotation.z = approach(dpadPivot.rotation.z, isDown('left') ? 0.1 : isDown('right') ? -0.1 : 0, 0.5);
  }
  if (padMesh) {
    const sx = stick.x || stick.gx, sy = stick.y || wheel(now) || stick.gy;
    padMesh.position.x = approach(padMesh.position.x, padMesh.userData.rest.x + sx * 0.28, 0.4);
    padMesh.position.z = approach(padMesh.position.z, padMesh.userData.rest.z + sy * 0.28, 0.4);
  }
  for (const s of sliderParts) s.position.z = approach(s.position.z, s.userData.rest.z + depth * SLIDER_TRAVEL, 0.5);
}

// ---------------------------------------------------------------- frame loop

function frame(now) {
  requestAnimationFrame(frame);
  writeInput(now);
  animateOpening(now);
  animateParts(now);

  const status = memory ? readI('status') : 0;
  if (status === 3 && !bootError) bootMessage('The emulator hit an error.', true);
  const frames = status === 2 ? readI('framesTotal') : 0;
  if (frames > 2 && screenTop && screenBottom) {
    if (frames !== lastFrame) { lastFrame = frames; frameTex.needsUpdate = true; }
    const on = depth >= 0.05;
    // Alternating the two eye images a few times a second lets the brain fuse the depth.
    const wiggleEye = on && mode3d === 'wiggle' && Math.floor(now / (190 - 90 * depth)) % 2 ? EYE_W : 0;
    showFrame(screenTop, TOP, wiggleEye, on && mode3d === 'anaglyph' ? 1 : 0);
    showFrame(screenBottom, BOTTOM);
  } else if (opened) {
    drawBootScreen(now);
    topTex.needsUpdate = true;
  }

  if (!openStart && controls.enabled) controls.update();
  // The emulator makes 60 frames a second; drawing the scene faster on a 120 or 144 Hz
  // display only doubles the GPU work.
  if (now < nextRender - 2) return;
  nextRender = Math.max(nextRender + 1000 / 60, now);
  renderer.render(scene, camera);
}
let nextRender = 0;
requestAnimationFrame(frame);
