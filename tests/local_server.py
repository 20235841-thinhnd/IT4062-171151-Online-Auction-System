"""Run a fresh auction server with isolated credentials and logs."""
import os
import signal
import socket
import subprocess
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path


@contextmanager
def local_server(log_path=None):
    binary = Path(os.getenv("SERVER_BIN", "bin/server")).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        for directory in ("logs", "data"):
            Path(tmp, directory).mkdir()
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            address = probe.getsockname()
        proc = subprocess.Popen([binary, str(address[1]), "--fast-timer"],
                                cwd=tmp, stdout=subprocess.DEVNULL)
        try:
            for _ in range(100):
                if proc.poll() is not None:
                    raise RuntimeError("Server exited during startup")
                try:
                    with socket.create_connection(address, timeout=1) as sock:
                        if sock.recv(7, socket.MSG_WAITALL) == b"OK|200|":
                            break
                except ConnectionRefusedError:
                    time.sleep(.05)
            else:
                raise TimeoutError("Server startup")
            yield address
        finally:
            exited = proc.poll() is not None
            if not exited:
                proc.send_signal(signal.SIGINT)
            try:
                status = proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                raise
            if exited or status:
                raise RuntimeError(f"Unexpected server exit ({status})")
            if log_path:
                log = Path(tmp, "logs/server.log").read_text()
                Path(log_path).parent.mkdir(exist_ok=True)
                Path(log_path).write_text(log)
