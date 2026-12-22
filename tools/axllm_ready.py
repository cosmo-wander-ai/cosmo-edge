#!/usr/bin/env python3
"""Wait for the local AXLLM runner to serve the package in its working directory.

Use as ExecStartPost on the runner unit, with the engine ordered After it.
This is a one-time cold-start check. It does not run during frame processing.
"""
import argparse
from http.client import HTTPConnection, HTTPException
import json
from pathlib import Path
import time


def serves_vision(reply, model):
    rows = reply.get("data") if isinstance(reply, dict) else None
    if not isinstance(rows, list):
        return False
    return any(isinstance(row, dict) and row.get("id") == model
               and isinstance(row.get("capabilities"), dict)
               and row["capabilities"].get("vision") is True for row in rows)


def wait_ready(model, port, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        client = HTTPConnection("127.0.0.1", port, timeout=1)
        try:
            client.request("GET", "/v1/models")
            response = client.getresponse()
            if response.status == 200 and serves_vision(json.load(response), model):
                return True
        except (HTTPException, OSError, ValueError):
            pass  # The listener becomes ready only after all layers have loaded.
        finally:
            client.close()
        time.sleep(0.25)
    return False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=18891)
    parser.add_argument("--timeout", type=int, default=35)
    args = parser.parse_args()
    name = json.loads(Path("config.json").read_bytes()).get("model_name")
    if not isinstance(name, str) or not name:
        parser.error("Missing model_name in config.json")
    if not wait_ready(name, args.port, args.timeout):
        raise SystemExit("AXLLM did not advertise the configured vision model in time")
    print("AXLLM vision model ready")
