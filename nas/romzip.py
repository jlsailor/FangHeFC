"""List ZIP cartridge metadata and read a single selected member from an open file."""
import io
import os
import stat
import zipfile
import zlib
from contextlib import contextmanager
from dataclasses import dataclass

ROM_LIMIT = 64 * 1024 * 1024
INDEX_LIMIT = 8 * 1024 * 1024


class ZipProblem(ValueError):
    pass


class _ZipReader:
    """zipfile reads the central directory in one allocation. Bound that read."""
    def __init__(self, handle):
        self.handle = handle
        self.size = os.fstat(handle.fileno()).st_size
        self.seek = handle.seek
        self.tell = handle.tell
        self.seekable = handle.seekable

    def read(self, count=-1):
        if count < 0:
            count = max(0, self.size - self.tell())
        if count > INDEX_LIMIT:
            raise ZipProblem("ZIP 目录索引超过 8 MiB，请拆分合集。")
        return self.handle.read(count)


@contextmanager
def _open(handle):
    try:
        with zipfile.ZipFile(_ZipReader(handle)) as archive:
            yield archive
    except (zipfile.BadZipFile, UnicodeError, EOFError, zlib.error) as error:
        raise ZipProblem("ZIP 内容损坏或不完整，请重新复制或解压检查。") from error
    except NotImplementedError as error:
        raise ZipProblem("此 ZIP 使用了无法读取的压缩方式。") from error


@dataclass(frozen=True)
class Member:
    index: int
    name: str
    raw_name: str
    crc: int
    size: int


def _name(info):
    name = info.filename
    # Old Chinese archives often store UTF-8 or GBK bytes with the UTF-8 flag unset.
    if not (info.flag_bits & 0x800) and not name.isascii() and name == info.orig_filename:
        raw = name.encode("cp437")
        for encoding in ("utf-8", "gb18030"):
            try:
                name = raw.decode(encoding)
                break
            except UnicodeDecodeError:
                pass
    return name.replace("\\", "/")


def _member_error(info):
    if info.flag_bits & (1 | 0x40):
        return "有加密卡带，请使用无密码 ZIP。"
    if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or info.flag_bits & 0x20:
        return "有卡带使用了其他压缩方式，请用标准 ZIP（Deflate）重新打包。"
    if not 16 <= info.file_size <= ROM_LIMIT or info.compress_size > ROM_LIMIT + (1 << 20):
        return "有卡带为空、不完整或超过 64 MiB。"
    return ""


def index_zip(handle):
    members, issues = [], set()
    with _open(handle) as archive:
        for idx, info in enumerate(archive.infolist()):
            name = _name(info)
            parts = name.split("/")
            if not name.lower().endswith(".nes") or "__MACOSX" in parts or parts[-1].startswith("._"):
                continue
            if stat.S_IFMT(info.external_attr >> 16) not in (0, stat.S_IFREG) or info.external_attr & 0x10:
                continue
            if ".." in parts or name.startswith("/") or "\x00" in info.orig_filename:
                continue
            reason = _member_error(info)
            if reason:
                issues.add(reason)
                continue
            path = "/".join(part for part in parts if part not in ("", "."))
            members.append(Member(idx, path, info.orig_filename, info.CRC, info.file_size))
    return members, sorted(issues)


def read_member(handle, member):
    with _open(handle) as archive:
        infos = archive.infolist()
        if member.index >= len(infos):
            raise ZipProblem("ZIP 已更改，请重新扫描游戏库。")
        info = infos[member.index]
        if (info.orig_filename, info.CRC, info.file_size) != (member.raw_name, member.crc, member.size):
            raise ZipProblem("ZIP 已更改，请重新扫描游戏库。")
        reason = _member_error(info)
        if reason:
            raise ZipProblem(reason)
        with archive.open(info) as src, io.BytesIO() as output:
            while chunk := src.read(256 * 1024):
                output.write(chunk)
            if output.tell() != member.size:
                raise ZipProblem("ZIP 中的卡带数据不完整。")
            return output.getvalue()
