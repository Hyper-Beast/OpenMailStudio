"""Optional B3 synthetic laboratory: observe a loopback origin independently.

No mailbox input, internet endpoint, runtime install or profile deletion. The executable
creates a NEW output directory and leaves profile artifacts available for inspection.
Zero loopback requests is a bounded observation, not a system-wide network guarantee.
"""
import argparse
import http.server
from pathlib import Path
import subprocess
import threading


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--experiment', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    requests = []

    class Origin(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append(self.path)
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b'OFFLINE POLICY FAILURE')

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Origin)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        result = subprocess.run([str(args.experiment.resolve()), str(args.output.resolve()),
                                 '', str(server.server_port)], capture_output=True,
                                text=True, encoding='utf-8', errors='replace', timeout=120)
        print(result.stdout)
        print(result.stderr)
        print(f'loopback_requests={len(requests)}; experiment_exit={result.returncode}')
        if result.returncode or requests:
            raise SystemExit(1)
    finally:
        server.shutdown()
        server.server_close()
        thread.join()


if __name__ == '__main__':
    main()
