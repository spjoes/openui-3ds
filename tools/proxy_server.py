#!/usr/bin/env python3
"""
Zero-dependency LAN HTTP->HTTPS streaming bridge for Nintendo 3DS Wi-Fi.
The 3DS hardware lacks modern TLS 1.3 cipher suites, so run this lightweight
proxy on your laptop/desktop to stream live OpenUI Lang responses from any
OpenAI-compatible LLM API (OpenAI, Anthropic proxy, OpenRouter, Ollama) directly
to OpenUI 3DS over local Wi-Fi.

Usage:
  export OPENAI_API_KEY="sk-..."
  python3 tools/proxy_server.py --port 8080 --model gpt-4o-mini
"""

import argparse
import http.server
import json
import os
import urllib.request


class OpenUI3DSBridgeHandler(http.server.BaseHTTPRequestHandler):
    api_url = "https://api.openai.com/v1/chat/completions"
    model = "gpt-4o-mini"

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length).decode("utf-8", errors="replace")
        try:
            body = json.loads(raw)
        except Exception:
            self.send_error(400, "Invalid JSON")
            return

        system_prompt = body.get("system", "Output valid OpenUI Lang 1.0.")
        api_key = os.environ.get("OPENAI_API_KEY", "")

        # Support both multi-turn OpenUI `messages` array and single-turn `prompt`
        messages = [{"role": "system", "content": system_prompt}]
        if isinstance(body.get("messages"), list) and body["messages"]:
            messages.extend(body["messages"])
        else:
            messages.append({"role": "user", "content": body.get("prompt", "Build a 3DS dashboard.")})

        payload = json.dumps({
            "model": self.model,
            "stream": True,
            "messages": messages,
        }).encode("utf-8")

        headers = {"Content-Type": "application/json"}
        if api_key:
            headers["Authorization"] = f"Bearer {api_key}"

        req = urllib.request.Request(self.api_url, data=payload, headers=headers, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=60) as upstream:
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "close")
                self.end_headers()
                while True:
                    chunk = upstream.read(256)
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    self.wfile.flush()
        except Exception as e:
            self.send_error(502, f"Upstream error: {e}")


def main():
    p = argparse.ArgumentParser(description="OpenUI 3DS Wi-Fi Streaming Bridge")
    p.add_argument("--host", default="0.0.0.0")
    p.add_argument("--port", type=int, default=8080)
    p.add_argument("--api-url", default="https://api.openai.com/v1/chat/completions")
    p.add_argument("--model", default="gpt-4o-mini")
    args = p.parse_args()

    OpenUI3DSBridgeHandler.api_url = args.api_url
    OpenUI3DSBridgeHandler.model = args.model

    server = http.server.ThreadingHTTPServer((args.host, args.port), OpenUI3DSBridgeHandler)
    print(f"[OpenUI 3DS Bridge] Listening on http://{args.host}:{args.port}/openui -> {args.api_url} ({args.model})")
    server.serve_forever()


if __name__ == "__main__":
    main()
