"""Single-household game library and checkpoint server for FangHe FC."""
import hashlib
import hmac
import json
import logging
import mimetypes
import os
import re
import secrets
import sqlite3
import stat
import time
from collections import deque
from contextlib import closing
from http import HTTPStatus
from http.cookies import SimpleCookie, CookieError
from pathlib import Path
from threading import Lock
from urllib.parse import unquote

from waitress import serve

BASE = Path(__file__).resolve().parent
ROMS = Path(os.getenv("ROM_DIR", "/roms"))
DEMO = Path(os.getenv("DEMO_FILE", str(BASE.parent / "demo" / "StarTrail.nes")))
DATA = Path(os.getenv("DATA_DIR", "/data"))
PASSWORD = os.environ.get("FC_PASSWORD", "").encode()
COOKIE_SECURE = os.getenv("FC_COOKIE_SECURE", "0") == "1"
SESSION_TTL = 7 * 86400
ROM_LIMIT = 64 * 1024 * 1024
STATE_LIMIT = 8 * 1024 * 1024
MUTATION_HEADER = "HTTP_X_FANGHE"
sessions = {}
failures = {}
auth_lock = Lock()
library_lock = Lock()
library = None
lookup = {}


class Problem(Exception):
    def __init__(self, code, message):
        self.code = code
        self.message = message


def database():
    return sqlite3.connect(DATA / "fanghe.sqlite3", timeout=10)


def initialize():
    if len(PASSWORD) < 12:
        raise SystemExit("FC_PASSWORD 至少需要 12 个字节，请编辑 .env 后重新创建容器。")
    DATA.mkdir(parents=True, exist_ok=True)
    with closing(database()) as db, db:
        db.execute("""CREATE TABLE IF NOT EXISTS states (
            game TEXT PRIMARY KEY, revision INTEGER NOT NULL,
            updated INTEGER NOT NULL, payload BLOB NOT NULL)""")


def response(code, body=b"", mime="application/json; charset=utf-8", headers=()):
    if isinstance(body, (dict, list)):
        body = json.dumps(body, ensure_ascii=False).encode()
    return code, body, [("Content-Type", mime), *headers]


def read_body(env, limit):
    try:
        n = int(env.get("CONTENT_LENGTH") or 0)
    except ValueError:
        raise Problem(400, "请求长度无效。")
    if not 0 < n <= limit:
        raise Problem(413, "请求为空或超过大小限制。")
    data = env["wsgi.input"].read(n)
    if len(data) != n:
        raise Problem(400, "接收的数据不完整。")
    return data


def cookie(value, age):
    flags = "; Secure" if COOKIE_SECURE else ""
    return ("Set-Cookie", f"fanghe={value}; Path=/; HttpOnly; SameSite=Strict; Max-Age={age}{flags}")


def session_token(env):
    jar = SimpleCookie()
    try:
        jar.load(env.get("HTTP_COOKIE", ""))
    except CookieError:
        return ""
    return jar["fanghe"].value if "fanghe" in jar else ""


def login(env):
    try:
        data = json.loads(read_body(env, 4096))
    except (ValueError, UnicodeError):
        raise Problem(400, "请输入访问密码。")
    if not isinstance(data, dict) or not isinstance(data.get("password"), str):
        raise Problem(400, "请输入访问密码。")
    now = time.monotonic()
    peer = env.get("REMOTE_ADDR", "")
    with auth_lock:
        for addr in list(failures):
            times = failures[addr]
            while times and times[0] <= now - 60:
                times.popleft()
            if not times:
                del failures[addr]
        times = failures.setdefault(peer, deque())
        if len(times) >= 8:
            raise Problem(429, "尝试次数过多，请在一分钟后重试。")
        if not hmac.compare_digest(PASSWORD, data["password"].encode()):
            times.append(now)
            raise Problem(401, "访问密码不正确。")
        failures.pop(peer, None)
        for token in list(sessions):
            if sessions[token] <= now:
                del sessions[token]
        token = secrets.token_urlsafe(32)
        sessions[token] = now + SESSION_TTL
    return response(200, {"ok": True}, headers=[cookie(token, SESSION_TTL)])


def scan():
    global library, lookup
    games, files, skipped = [], {}, 0

    def add(rel, demo=False):
        uid = "demo" if demo else hashlib.sha256(os.fsencode(str(rel))).hexdigest()
        folder = "" if str(rel.parent) == "." else rel.parent.as_posix()
        games.append(dict(id=uid, name=rel.name, folder=folder, demo=demo))
        files[uid] = None if demo else rel

    if DEMO.is_file():
        add(Path(DEMO.name), True)
    def on_error(error):
        nonlocal skipped
        if error.filename == str(ROMS):
            raise Problem(503, "无法读取游戏目录，请检查 /roms 挂载和读取权限。")
        skipped += 1
    for directory, dirs, names in os.walk(ROMS, onerror=on_error, followlinks=False):
        base = Path(directory)
        dirs[:] = [name for name in dirs if not (base / name).is_symlink()]
        for name in names:
            path = base / name
            if name.lower().endswith(".nes") and not path.is_symlink() and path.is_file():
                add(path.relative_to(ROMS))
    games.sort(key=lambda g: (g["demo"], g["name"].casefold(), g["folder"].casefold()))
    library = {"games": games, "skipped": skipped}
    lookup = files


def rom_bytes(uid):
    with library_lock:
        if library is None:
            scan()
        if uid not in lookup:
            raise Problem(404, "游戏已移走，请重新扫描。")
        rel = lookup[uid]
    try:
        if rel is None:
            return DEMO.read_bytes()
        # Anchor every component to the mount, including when a folder changes after a scan.
        folder = os.open(ROMS, os.O_DIRECTORY | os.O_RDONLY)
        try:
            for part in rel.parts[:-1]:
                child = os.open(part, os.O_DIRECTORY | os.O_NOFOLLOW | os.O_RDONLY, dir_fd=folder)
                os.close(folder)
                folder = child
            fd = os.open(rel.name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=folder)
            with os.fdopen(fd, "rb") as handle:
                info = os.fstat(fd)
                if not stat.S_ISREG(info.st_mode) or not 16 <= info.st_size <= ROM_LIMIT:
                    raise Problem(422, "请选择 64 MiB 以内的 NES 卡带文件。")
                data = handle.read(ROM_LIMIT + 1)
                if len(data) > ROM_LIMIT:
                    raise Problem(413, "游戏文件过大。")
                return data
        finally:
            os.close(folder)
    except OSError:
        raise Problem(404, "无法读取这张卡带，请检查权限或重新扫描。")


def checkpoints(env, method, game):
    with closing(database()) as db, db:
        if method == "GET":
            row = db.execute("SELECT revision, updated, payload FROM states WHERE game=?", (game,)).fetchone()
            if row is None:
                return response(204)
            revision, updated, payload = row
            return response(200, payload, "application/octet-stream",
                            [("ETag", f'"{revision}"'), ("X-Saved-At", str(updated))])
        if method == "PUT":
            payload = read_body(env, STATE_LIMIT)
            core_size = int.from_bytes(payload[4:8], "little")
            ram_size = int.from_bytes(payload[8:12], "little")
            if payload[:4] != b"FHW1" or not core_size or 12 + core_size + ram_size != len(payload):
                raise Problem(422, "存档格式无效。")
            tag = env.get("HTTP_IF_MATCH", "")
            if not re.fullmatch(r'"[0-9]{1,15}"', tag):
                raise Problem(428, "请先读取服务器上的存档。")
            expected = int(tag[1:-1])
            db.execute("BEGIN IMMEDIATE")
            row = db.execute("SELECT revision FROM states WHERE game=?", (game,)).fetchone()
            if expected != (row[0] if row else 0):
                raise Problem(409, "另一台设备已同步新进度。请先读取 NAS 存档。")
            revision, now = expected + 1, int(time.time())
            db.execute("INSERT OR REPLACE INTO states VALUES(?,?,?,?)", (game, revision, now, payload))
            return response(200, {"revision": revision, "updated": now})


def dispatch(env):
    path = env.get("PATH_INFO", "")
    method = env["REQUEST_METHOD"]
    if path == "/health" and method == "GET":
        return response(200, {"ready": True})
    if method not in ("GET", "POST", "PUT"):
        raise Problem(405, "不支持此操作。")
    if method != "GET" and env.get(MUTATION_HEADER) != "1":
        raise Problem(403, "请通过游戏网页操作。")
    if path == "/api/login" and method == "POST":
        return login(env)
    if path.startswith("/api/"):
        token = session_token(env)
        with auth_lock:
            if sessions.get(token, 0) <= time.monotonic():
                raise Problem(401, "请登录方盒 FC。")
            if path == "/api/logout" and method == "POST":
                sessions.pop(token, None)
                return response(200, {"ok": True}, headers=[cookie("", 0)])
        if (path, method) in (("/api/games", "GET"), ("/api/rescan", "POST")):
            with library_lock:
                if library is None or method == "POST":
                    scan()
                return response(200, library)
        if method == "GET" and re.fullmatch(r"/api/rom/(demo|[0-9a-f]{64})", path):
            data = rom_bytes(path.rsplit("/", 1)[1])
            return response(200, data, "application/octet-stream", [("X-Game-Hash", hashlib.sha256(data).hexdigest())])
        if method in ("GET", "PUT") and re.fullmatch(r"/api/state/[0-9a-f]{64}", path):
            return checkpoints(env, method, path.rsplit("/", 1)[1])
        raise Problem(404, "没有这个接口。")
    name = "index.html" if path == "/" else unquote(path[1:])
    if method == "GET" and name in {"index.html", "style.css", "app.js", "engine.js", "controls.js", "core.wasm", "startrail.png"}:
        mime = mimetypes.guess_type(name)[0] or "application/octet-stream"
        return response(200, (BASE / "static" / name).read_bytes(), mime)
    raise Problem(404, "找不到页面。")


def application(env, start_response):
    try:
        code, body, headers = dispatch(env)
    except Problem as error:
        code, body, headers = response(error.code, {"error": error.message})
    except Exception:
        logging.exception("Request failed")
        code, body, headers = response(500, {"error": "操作未完成，请检查 NAS 容器日志和存档目录权限。"})
    headers.extend([("Content-Length", str(len(body))), ("Cache-Control", "no-store"),
                    ("X-Content-Type-Options", "nosniff"), ("Referrer-Policy", "same-origin"),
                    ("Content-Security-Policy", "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'")])
    start_response(f"{code} {HTTPStatus(code).phrase}", headers)
    return [body]


if __name__ == "__main__":
    initialize()
    serve(application, host="0.0.0.0", port=8080, threads=8, channel_timeout=60,
          max_request_body_size=STATE_LIMIT, max_request_header_size=16384)
