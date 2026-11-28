"""Cross-platform integration checks; uses an isolated database and port 3000."""
import concurrent.futures
import contextlib
import http.client
import json
import pathlib
import shutil
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]


def request(path, method="GET", body=None):
    conn = http.client.HTTPConnection("127.0.0.1", 3000, timeout=5)
    try:
        conn.request(method, path, body=body)
        response = conn.getresponse()
        data = response.read()
        assert response.status == 200, (path, response.status, data)
        return data
    finally:
        conn.close()


def exact(sock, count):
    data = b""
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        assert chunk, "Unexpected end of WebSocket stream"
        data += chunk
    return data


def websocket(path):
    sock = socket.create_connection(("127.0.0.1", 3000), timeout=8)
    sock.sendall((f"GET {path} HTTP/1.1\r\nHost: localhost\r\n"
                  "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                  "Sec-WebSocket-Version: 13\r\n\r\n").encode())
    header = b""
    while not header.endswith(b"\r\n\r\n"):
        header += exact(sock, 1)
    assert b"101 Switching Protocols" in header, header
    assert b"s3pPLMBiTxaQ9kYGzzhZRbK+xOo=" in header, header
    return sock


def frame(sock):
    header = exact(sock, 2)
    assert header[0] == 0x81, header
    size = header[1] & 127
    if size == 126:
        size = struct.unpack("!H", exact(sock, 2))[0]
    assert size < 65536
    return exact(sock, size)


def run(binary):
    # Do not accidentally test or terminate another server.
    with socket.socket() as probe:
        if sys.platform != "win32":
            probe.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        probe.bind(("127.0.0.1", 3000))
    with tempfile.TemporaryDirectory(prefix="iot3503-") as directory:
        work = pathlib.Path(directory)
        shutil.copytree(ROOT / "things", work / "things")
        shutil.copytree(ROOT / "mock-data", work / "mock-data")
        shutil.copy(ROOT / "example.html", work / "example.html")
        with (work / "process.log").open("wb") as log:
            process = subprocess.Popen([str(binary), str(work / "things")],
                                       cwd=work, stdout=log, stderr=log)
            try:
                for _ in range(100):
                    if process.poll() is not None:
                        raise RuntimeError((work / "process.log").read_text(errors="replace"))
                    try:
                        request("/api/overview")
                        break
                    except OSError:
                        time.sleep(0.1)
                else:
                    raise RuntimeError("Server did not become ready")

                assert b"html" in request("/").lower()
                assert json.loads(request("/api/v1/namespace/children"))
                found = json.loads(request("/api/v1/things/search?q=" +
                                          "%E8%81%94%E5%9F%B9"))
                assert len(found) >= 3, found
                geo = json.loads(request("/api/v1/things/geo?bbox=100,20,110,30"))
                assert len(geo) >= 3, geo
                td = json.loads(request("/api/v1/things/urn%3Aplatform%3Athing%3Abuilding-gate"))
                assert td["id"] == "urn:platform:thing:building-gate"
                assert request("/api/v1/proxy/things/canteen/properties/todayMenu")
                login = json.loads(request("/api/v1/auth/login", "POST",
                                           '{"username":"test","password":"test"}'))
                assert login["code"] == 200, login

                # Deliberately split both headers and body across TCP writes.
                with socket.create_connection(("127.0.0.1", 3000), timeout=5) as sock:
                    body = b'{"username":"split","password":"test"}'
                    sock.sendall(b"POST /api/v1/auth/login HTTP/1.1\r\nHost:")
                    time.sleep(0.05)
                    sock.sendall(b" localhost\r\nContent-Length: " + str(len(body)).encode() +
                                 b"\r\n\r\n" + body[:8])
                    time.sleep(0.05)
                    sock.sendall(body[8:])
                    response = http.client.HTTPResponse(sock)
                    response.begin()
                    assert response.status == 200
                    assert json.loads(response.read())["code"] == 200

                assert json.loads(request("/api/thing", "POST", '{"test":"raw message"}'))["status"] == "stored_raw"
                with websocket("/ws") as sock:
                    payload = b'{"test":"ws raw message"}'
                    mask = b"1234"
                    masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
                    sock.sendall(bytes([0x81, 0x80 | len(payload)]) + mask + masked)
                    assert frame(sock) == b"stored_raw"
                with websocket("/events/peopleCount") as sock:
                    assert 0 <= int(frame(sock)) <= 200
                with websocket("/events/videoStream") as sock:
                    assert json.loads(frame(sock))["t"] == "svg+xml"
                    # Abort while the server is still pushing; Linux must survive EPIPE.
                    sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("hh" if sys.platform == "win32" else "ii", 1, 0))
                time.sleep(2.2)
                with concurrent.futures.ThreadPoolExecutor(max_workers=8) as executor:
                    results = list(executor.map(lambda _: json.loads(request("/api/overview")), range(32)))
                assert all("devices" in result for result in results)
                assert json.loads(request("/api/logs"))["count"] > 0
                assert (work / "thing.db").is_file()
                with contextlib.closing(sqlite3.connect(work / "thing.db")) as database:
                    assert database.execute("SELECT COUNT(*) FROM ws_messages").fetchone()[0] == 2
                    assert database.execute("SELECT COUNT(*) FROM 物表").fetchone()[0] == 0
                    assert database.execute("SELECT COUNT(*) FROM 功能表项").fetchone()[0] == 0
                assert (work / "server.log").is_file()
                assert process.poll() is None
                print("PASS: HTTP, split requests, TD search/geo, SQLite, WebSocket, disconnect, concurrency, logs")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python tests/smoke.py <path-to-main>")
    run(pathlib.Path(sys.argv[1]).resolve())
