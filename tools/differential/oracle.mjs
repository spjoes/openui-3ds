// Differential test oracle: the official @openuidev/lang-core decides the expected result.
//
// Generates programs from the official fixtures and writes one JSON line per case with what
// lang-core makes of it, in the canonical form of spec/fixtures/1.0/README.md. The C++
// runner (test_conformance --differential) then checks libopenui against every line with
// the same comparison rules as the official suite.
//
//   node oracle.mjs <spec/fixtures/1.0> <out.jsonl>
//
// Cases, for each official program (input.oui, the joined chunks.json, or the merged patch):
//   batch    every prefix, cut at each code point, parsed as a whole program
//   partial  every prefix pushed to a streaming parser that hasn't been told the stream ended
//   stream   the whole program in random chunks, then the end of the stream
//   mutant   the program with a span deleted, duplicated or swapped, or a token dropped in
//
// The summary below follows packages/lang-core/src/__tests__/conformance.test.ts upstream (MIT).
import fs from "node:fs";
import path from "node:path";
import * as z from "zod/v4";
import {
  createLibrary,
  createParser,
  createStore,
  createStreamingParser,
  defineComponent,
  evaluate,
  evaluateRoot,
  markReactive,
  mergeStatements,
} from "@openuidev/lang-core";

const [fixtures, outPath] = process.argv.slice(2);
if (!fixtures || !outPath) {
  console.error("usage: node oracle.mjs <spec/fixtures/1.0> <out.jsonl>");
  process.exit(2);
}

// lang-core logs a warning for some partial programs; the cases record its answer anyway.
console.warn = () => {};

const spec = JSON.parse(fs.readFileSync(path.join(fixtures, "library.json"), "utf8"));
const schema = spec.schema;
const FUNCTIONS = { Upper: ({ text }) => String(text ?? "").toUpperCase() };

const library = {
  ...createLibrary({
    components: Object.entries(spec.components).map(([name, { signature, description }]) => {
      const bindable = new Set([...signature.matchAll(/(\w+)\??: \$binding</g)].map((m) => m[1]));
      const props = Object.keys(spec.schema.$defs[name].properties ?? {}).map((key) => {
        const s = z.any();
        if (bindable.has(key)) markReactive(s);
        return [key, s];
      });
      return defineComponent({ name, description, props: z.object(Object.fromEntries(props)), component: null });
    }),
    root: spec.root,
  }),
  toJSONSchema: () => schema,
};
const functions = Object.fromEntries(
  Object.entries(schema.functions ?? {}).map(([name, f]) => [name, { ...f, fn: FUNCTIONS[name] }]),
);
const actionParams = Object.fromEntries(
  Object.entries(schema.actions ?? {}).map(([name, a]) => [name, Object.keys(a.params.properties ?? {})]),
);
const json = (v) => (v === undefined ? v : JSON.parse(JSON.stringify(v)));

function summarizeAction(s, ev) {
  switch (s.type) {
    case "continue_conversation":
      return { action: "ToAssistant", args: s.context == null ? [s.message] : [s.message, s.context] };
    case "open_url":
      return { action: "OpenUrl", args: [s.url] };
    case "set":
      return { action: "Set", args: [s.target, ev(s.valueAST) ?? null] };
    case "reset":
      return { action: "Reset", args: s.targets };
    case "run":
      return { action: "Run", args: [s.statementId] };
    default: {
      const params = s.params ?? {};
      const keys = actionParams[s.name] ?? Object.keys(params);
      return { action: s.name, args: keys.map((k) => summarize(params[k], ev)) };
    }
  }
}

function summarize(v, ev) {
  if (v == null || typeof v !== "object") return v ?? null;
  if (Array.isArray(v)) return v.map((x) => summarize(x, ev));
  if (v.type === "element") {
    const props = Object.entries(v.props)
      .map(([k, pv]) => [k, summarize(pv, ev)])
      .filter(([, s]) => s !== null);
    return { type: v.typeName, props: Object.fromEntries(props) };
  }
  if (Array.isArray(v.steps)) return { actions: v.steps.map((s) => summarizeAction(s, ev)) };
  if (v.__reactive === "assign") return { $binding: v.target };
  return Object.fromEntries(Object.entries(v).map(([k, pv]) => [k, summarize(pv, ev)]));
}

function canonical(result) {
  const store = createStore();
  store.initialize(result.stateDeclarations ?? {}, {});
  const ctx = {
    getState: (name) => store.get(name) ?? null,
    resolveRef: (name) => {
      const q = result.queryStatements.find((s) => s.statementId === name);
      if (q) return q.defaultsAST ? evaluate(q.defaultsAST, ctx) : null;
      const m = result.mutationStatements.some((s) => s.statementId === name);
      return m ? { status: "idle", data: null, error: null } : null;
    },
    functions,
    actions: schema.actions,
  };
  const runtimeErrors = [];
  const tree = evaluateRoot(result, { ctx, library, store, errors: runtimeErrors });
  const errors = [...result.meta.errors, ...runtimeErrors];
  return json({
    root: summarize(tree, (ast) => evaluate(ast, ctx)),
    errors: errors.map(({ code, statementId }) => ({ code, statementId })),
    unresolved: result.meta.unresolved,
    orphans: result.meta.orphaned,
    incomplete: result.meta.incomplete,
    state: result.stateDeclarations ?? {},
  });
}

const batch = (text) => canonical(createParser(schema, spec.root).parse(text));
function streamed(chunks, complete) {
  const p = createStreamingParser(schema, spec.root);
  chunks.forEach((c, i) => p.push(c, complete && i === chunks.length - 1));
  return canonical(p.getResult(complete));
}

// A fixed seed, so every run writes the same cases.
let seed = 0x3d5;
const rand = (n) => {
  seed = (seed + 0x6d2b79f5) | 0;
  let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return (((t ^ (t >>> 14)) >>> 0) % n);
};
const TOKENS = ["(", ")", "[", "]", "{", "}", ",", "\"", "=", "\n", "$x", "@Set", "null", "1.5", "Stack(", "root = "];
function mutate(text) {
  const cp = Array.from(text);
  const a = rand(cp.length + 1);
  const b = Math.min(cp.length, a + 1 + rand(24));
  switch (rand(4)) {
    case 0: cp.splice(a, b - a); break;                                  // delete a span
    case 1: cp.splice(b, 0, ...cp.slice(a, b)); break;                   // duplicate it
    case 2: cp.splice(a, 0, TOKENS[rand(TOKENS.length)]); break;          // drop a token in
    default: {                                                            // swap two lines
      const lines = text.split("\n");
      const i = rand(lines.length), j = rand(lines.length);
      [lines[i], lines[j]] = [lines[j], lines[i]];
      return lines.join("\n");
    }
  }
  return cp.join("");
}
function randomChunks(text) {
  const cp = Array.from(text);
  const out = [];
  for (let i = 0; i < cp.length;) {
    const n = 1 + rand(32);
    out.push(cp.slice(i, i + n).join(""));
    i += n;
  }
  return out;
}

// The official program cases, as text.
const programs = [];
for (const area of fs.readdirSync(fixtures, { withFileTypes: true }).filter((d) => d.isDirectory()).map((d) => d.name).sort()) {
  for (const name of fs.readdirSync(path.join(fixtures, area)).sort()) {
    const dir = path.join(fixtures, area, name);
    const has = (f) => fs.existsSync(path.join(dir, f));
    const read = (f) => fs.readFileSync(path.join(dir, f), "utf8");
    if (!fs.statSync(dir).isDirectory() || has("validation.json")) continue;
    let text;
    if (has("chunks.json")) text = JSON.parse(read("chunks.json")).join("");
    else if (has("patch.oui")) text = mergeStatements(read("input.oui"), read("patch.oui"));
    else if (has("input.oui")) text = read("input.oui");
    else continue;
    programs.push({ id: `${area}/${name}`, text, expected: JSON.parse(read("expected.json")), chunks: has("chunks.json") });
  }
}

// First, the oracle must reproduce every official expected.json with the official rules.
const norm = (v) => JSON.stringify(v ?? null);
const asSet = (xs) => norm([...new Set(xs ?? [])].sort());
function agrees(want, got) {
  const pool = [...got.errors];
  const errorsOk = want.errors.length === got.errors.length && [...want.errors]
    .sort((a, b) => Object.keys(b).length - Object.keys(a).length)
    .every((e) => {
      const i = pool.findIndex((a) => Object.entries(e).every(([k, v]) => norm(v) === norm(a[k])));
      return i !== -1 && pool.splice(i, 1).length === 1;
    });
  return errorsOk && norm(want.root) === norm(got.root) && norm(want.incomplete) === norm(got.incomplete)
    && asSet(want.unresolved) === asSet(got.unresolved) && asSet(want.orphans) === asSet(got.orphans)
    && (!("state" in want) || norm(want.state) === norm(got.state));
}
const disagree = programs.filter((p) => !agrees(p.expected, batch(p.text))).map((p) => p.id);
if (disagree.length) {
  console.error(`oracle: lang-core disagrees with the official expected.json on ${disagree.join(", ")}`);
  process.exit(1);
}

const out = fs.openSync(outPath, "w");
const counts = { batch: 0, partial: 0, stream: 0, mutant: 0, skipped: 0 };
function emit(kind, id, input, expectedFn) {
  let expected;
  try {
    expected = expectedFn();
  } catch {
    counts.skipped++;  // lang-core threw: no reference answer to compare with
    return;
  }
  fs.writeSync(out, JSON.stringify({ id: `${kind} ${id}`, ...input, expected }) + "\n");
  counts[kind]++;
}

for (const { id, text } of programs) {
  const cp = Array.from(text);
  for (let k = 1; k <= cp.length; k++) {
    const prefix = cp.slice(0, k).join("");
    emit("batch", `${id} @${k}`, { text: prefix }, () => batch(prefix));
    emit("partial", `${id} @${k}`, { chunks: [prefix], complete: false }, () => streamed([prefix], false));
  }
  for (let r = 0; r < 5; r++) {
    const chunks = randomChunks(text);
    emit("stream", `${id} #${r}`, { chunks, complete: true }, () => streamed(chunks, true));
  }
  for (let r = 0; r < 40; r++) {
    const m = mutate(text);
    emit("mutant", `${id} #${r}`, { text: m }, () => batch(m));
  }
}
fs.closeSync(out);
console.log(`oracle: lang-core matches all ${programs.length} official expected.json files; wrote ${JSON.stringify(counts)}`);
