"""Pure-Python Valve VPK, KeyValues1 (.txt), and KV3 v5 (.vdata_c) readers."""

from __future__ import annotations

import os
import struct
import zlib
from typing import Any, Iterable


def read_vpk_files(vpk_dir_path: str, targets: Iterable[str]) -> dict[str, bytes]:
    """Read one or more files from a Source 2 VPK (_dir.vpk) in a single pass."""
    target_set = {t.replace("\\", "/").lstrip("/") for t in targets}
    results: dict[str, bytes] = {}
    if not target_set or not os.path.exists(vpk_dir_path):
        return results

    with open(vpk_dir_path, "rb") as f:
        sig, ver, tree_size = struct.unpack("<III", f.read(12))
        if sig != 0x55AA1234:
            raise ValueError(f"Invalid VPK signature: {sig:#x}")
        if ver not in (1, 2):
            raise ValueError(f"Unsupported VPK version {ver}")
        if ver == 2:
            f.read(16)
        inline_base = f.tell() + tree_size

        def read_cstr() -> str:
            buf = bytearray()
            while True:
                b = f.read(1)
                if not b or b == b"\x00":
                    return buf.decode("utf-8", errors="replace")
                buf.extend(b)

        while True:
            ext = read_cstr()
            if not ext:
                break
            while True:
                folder = read_cstr()
                if not folder:
                    break
                while True:
                    name = read_cstr()
                    if not name:
                        break
                    _crc, preload_bytes, archive_idx, entry_off, entry_len, _term = struct.unpack(
                        "<IHHIIH", f.read(18)
                    )
                    full = f"{folder}/{name}.{ext}" if folder != " " else f"{name}.{ext}"
                    if full in target_set:
                        preload = f.read(preload_bytes) if preload_bytes else b""
                        data = preload
                        if entry_len > 0:
                            if archive_idx == 0x7FFF:
                                resume = f.tell()
                                f.seek(inline_base + entry_off)
                                data += f.read(entry_len)
                                f.seek(resume)
                            else:
                                arch_path = vpk_dir_path.removesuffix("_dir.vpk") + f"_{archive_idx:03d}.vpk"
                                with open(arch_path, "rb") as af:
                                    af.seek(entry_off)
                                    data += af.read(entry_len)
                        if len(data) != preload_bytes + entry_len or zlib.crc32(data) != _crc:
                            raise ValueError(f"Damaged VPK entry: {full}")
                        results[full] = data
                        if len(results) == len(target_set):
                            return results
                    elif preload_bytes:
                        f.seek(preload_bytes, 1)
    return results


def lz4_decompress(src: bytes) -> bytes:
    """Pure-Python LZ4 raw block decompressor."""
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        lit_len = token >> 4
        if lit_len == 15:
            while i < n:
                b = src[i]
                i += 1
                lit_len += b
                if b != 255:
                    break
        if i + lit_len > n:
            raise ValueError(f"Truncated LZ4 literal: need {lit_len} bytes, only {n - i} left")
        out.extend(src[i : i + lit_len])
        i += lit_len
        if i >= n:
            break
        if i + 2 > n:
            raise ValueError("Truncated LZ4 match offset")
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        if offset == 0 or offset > len(out):
            raise ValueError(f"Invalid LZ4 match offset {offset} (output size {len(out)})")
        match_len = (token & 0x0F) + 4
        if (token & 0x0F) == 15:
            while i < n:
                b = src[i]
                i += 1
                match_len += b
                if b != 255:
                    break
        start = len(out) - offset
        for j in range(match_len):
            out.append(out[start + j])
    return bytes(out)


def extract_vrf_block(raw: bytes, block_name: bytes = b"DATA") -> bytes:
    """Extract a named block (default DATA) from a Source 2 VRF binary file."""
    _file_size, _hdr_ver, _ver, block_off, block_cnt = struct.unpack_from("<IHHII", raw, 0)
    pos = 8 + block_off
    for _ in range(block_cnt):
        btype = raw[pos : pos + 4]
        boff, bsize = struct.unpack_from("<II", raw, pos + 4)
        if btype == block_name:
            abs_off = pos + 4 + boff
            return raw[abs_off : abs_off + bsize]
        pos += 12
    raise ValueError(f"VRF block {block_name!r} not found")


def decode_kv3_v5(block: bytes) -> Any:
    """Decode a Source 2 KV3 v5 binary DATA block (uncompressed or LZ4)."""
    if block[:4] != b"\x053VK":
        raise ValueError(f"Expected KV3 v5 magic, got {block[:4]!r}")

    hdr = struct.unpack_from("<25I", block, 20)
    comp_method = hdr[0]
    str_bytes_len = hdr[2]
    c_aux_ints4 = hdr[3]
    c_aux_ints8 = hdr[4]
    count_types = hdr[5]
    u0, c0, u1, c1 = hdr[13], hdr[14], hdr[15], hdr[16]
    c_bytes1, c_bytes2, c_ints4, c_ints8, _c_unk, c_objs, _c_arrs, _c_unk2 = hdr[17:25]

    if comp_method == 1:
        dec0 = lz4_decompress(block[120 : 120 + c0])
        dec1 = lz4_decompress(block[120 + c0 : 120 + c0 + c1])
    elif comp_method == 0:
        dec0 = block[120 : 120 + u0]
        dec1 = block[120 + u0 : 120 + u0 + u1]
    else:
        raise ValueError(f"Unsupported KV3 v5 compression method: {comp_method}")

    strings = [s.decode("utf-8", errors="replace") for s in dec0[:str_bytes_len].split(b"\x00")[:-1]]

    # Auxiliary typed-array buffer in dec0 right after the string table (used by type 25!)
    ap = str_bytes_len
    if ap % 4:
        ap += 4 - (ap % 4)
    aux_ints4_raw = struct.unpack_from(f"<{c_aux_ints4}I", dec0, ap) if c_aux_ints4 and ap + c_aux_ints4 * 4 <= len(dec0) else ()
    ap += c_aux_ints4 * 4
    if ap % 8:
        ap += 8 - (ap % 8)
    aux_ints8 = struct.unpack_from(f"<{c_aux_ints8}Q", dec0, ap) if c_aux_ints8 and ap + c_aux_ints8 * 8 <= len(dec0) else ()
    # First int32 of dec0 aux table is the string count when strings are present
    ai4 = 1 if (aux_ints4_raw and aux_ints4_raw[0] == len(strings)) else 0
    ai8 = 0

    p = 0
    obj_counts = struct.unpack_from(f"<{c_objs}I", dec1, p)
    p += c_objs * 4
    bytes1 = dec1[p : p + c_bytes1]
    p += c_bytes1
    if c_bytes2:
        if p % 2:
            p += 1
        shorts2 = struct.unpack_from(f"<{c_bytes2}H", dec1, p)
        p += c_bytes2 * 2
    else:
        shorts2 = ()
    if c_ints4:
        if p % 4:
            p += 4 - (p % 4)
        ints4 = struct.unpack_from(f"<{c_ints4}I", dec1, p)
        p += c_ints4 * 4
    else:
        ints4 = ()
    if c_ints8:
        if p % 8:
            p += 8 - (p % 8)
        ints8 = struct.unpack_from(f"<{c_ints8}Q", dec1, p)
        p += c_ints8 * 8
    else:
        ints8 = ()
    types = dec1[p : p + count_types]

    ti = oi = ii = bi = i8 = 0

    def read_aux_val(et: int) -> Any:
        nonlocal ai4, ai8
        eb = et & 0x7F
        if eb == 11:  # INT32
            v = struct.unpack("<i", struct.pack("<I", aux_ints4_raw[ai4]))[0]
            ai4 += 1
            return v
        if eb == 12:  # UINT32
            v = aux_ints4_raw[ai4]
            ai4 += 1
            return v
        if eb == 19:  # FLOAT
            v = struct.unpack("<f", struct.pack("<I", aux_ints4_raw[ai4]))[0]
            ai4 += 1
            return v
        if eb == 6:  # STRING
            idx = aux_ints4_raw[ai4]
            ai4 += 1
            return strings[idx] if idx != 0xFFFFFFFF else ""
        if eb == 5:  # DOUBLE
            v = struct.unpack("<d", struct.pack("<Q", aux_ints8[ai8]))[0]
            ai8 += 1
            return v
        if eb == 3:  # INT64
            v = struct.unpack("<q", struct.pack("<Q", aux_ints8[ai8]))[0]
            ai8 += 1
            return v
        if eb == 4:  # UINT64
            v = aux_ints8[ai8]
            ai8 += 1
            return v
        return read_val(et)

    def read_val(t: int | None = None) -> Any:
        nonlocal ti, oi, ii, bi, i8
        if t is None:
            t = types[ti]
            ti += 1
            if t & 0x80:
                ti += 1  # skip flag byte once when consuming from the types stream
        bt = t & 0x7F

        if bt == 1:  # NULL
            return None
        if bt == 2:  # BOOL
            v = bool(bytes1[bi])
            bi += 1
            return v
        if bt == 3:  # INT64
            v = struct.unpack("<q", struct.pack("<Q", ints8[i8]))[0]
            i8 += 1
            return v
        if bt == 4:  # UINT64
            v = ints8[i8]
            i8 += 1
            return v
        if bt == 5:  # DOUBLE
            v = struct.unpack("<d", struct.pack("<Q", ints8[i8]))[0]
            i8 += 1
            return v
        if bt == 6:  # STRING
            idx = ints4[ii]
            ii += 1
            return strings[idx] if idx != 0xFFFFFFFF else ""
        if bt == 8:  # ARRAY
            ln = ints4[ii]
            ii += 1
            return [read_val() for _ in range(ln)]
        if bt == 9:  # OBJECT
            cnt = obj_counts[oi]
            oi += 1
            obj: dict[str, Any] = {}
            for _ in range(cnt):
                kidx = ints4[ii]
                ii += 1
                obj[strings[kidx]] = read_val()
            return obj
        if bt == 10:  # ARRAY_TYPED
            ln = ints4[ii]
            ii += 1
            et = types[ti]
            ti += 1
            if et & 0x80:
                ti += 1  # skip flag byte once for the array's element type
            et &= 0x7F
            return [read_val(et) for _ in range(ln)]
        if bt == 11:  # INT32
            v = struct.unpack("<i", struct.pack("<I", ints4[ii]))[0]
            ii += 1
            return v
        if bt == 12:  # UINT32
            v = ints4[ii]
            ii += 1
            return v
        if bt == 13:  # TRUE
            return True
        if bt == 14:  # FALSE
            return False
        if bt == 15:  # INT64_ZERO
            return 0
        if bt == 16:  # INT64_ONE
            return 1
        if bt == 17:  # DOUBLE_ZERO
            return 0.0
        if bt == 18:  # DOUBLE_ONE
            return 1.0
        if bt == 19:  # FLOAT
            v = struct.unpack("<f", struct.pack("<I", ints4[ii]))[0]
            ii += 1
            return v
        if bt == 20:  # INT32_AS_BYTE
            v = bytes1[bi]
            bi += 1
            return v
        if bt == 21:  # UINT32_AS_BYTE
            v = bytes1[bi]
            bi += 1
            return v
        if bt == 22:  # ARRAY_TYPE_BYTE_LENGTH
            ln = bytes1[bi]
            bi += 1
            return [read_val() for _ in range(ln)]
        if bt == 24:  # ARRAY_TYPED_BYTE_LENGTH
            ln = bytes1[bi]
            bi += 1
            et = types[ti]
            ti += 1
            if et & 0x80:
                ti += 1  # skip flag byte once for the array's element type
            et &= 0x7F
            return [read_val(et) for _ in range(ln)]
        if bt == 25:  # ARRAY_TYPED_AUX_BUFFER
            ln = bytes1[bi]
            bi += 1
            et = types[ti]
            ti += 1
            if et & 0x80:
                ti += 1  # skip flag byte once for the array's element type
            et &= 0x7F
            return [read_aux_val(et) for _ in range(ln)]
        raise ValueError(f"Unsupported KV3 v5 value type {bt} (raw={t}) at ti={ti - 1}")

    _ = shorts2  # reserved for future binary types
    return read_val()


def decode_vdata_file(raw_vdata: bytes) -> Any:
    """Decode a compiled .vdata_c binary file into Python objects."""
    return decode_kv3_v5(extract_vrf_block(raw_vdata, b"DATA"))


def _tokenize_kv1(text: str) -> list[tuple[str, str]]:
    """Tokenize Valve KeyValues1 (.txt) text into (kind, value) tuples."""
    tokens: list[tuple[str, str]] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in " \t\r\n":
            i += 1
            continue
        if ch == "/" and i + 1 < n and text[i + 1] == "/":
            nl = text.find("\n", i + 2)
            if nl == -1:
                break
            i = nl + 1
            continue
        if ch == "{":
            tokens.append(("LBRACE", "{"))
            i += 1
            continue
        if ch == "}":
            tokens.append(("RBRACE", "}"))
            i += 1
            continue
        if ch == '"':
            i += 1
            buf: list[str] = []
            while i < n:
                c = text[i]
                if c == "\\" and i + 1 < n:
                    nxt = text[i + 1]
                    if nxt == "n":
                        buf.append("\n")
                    elif nxt == "t":
                        buf.append("\t")
                    elif nxt in ('"', "\\"):
                        buf.append(nxt)
                    else:
                        buf.append(nxt)
                    i += 2
                    continue
                if c == '"':
                    i += 1
                    break
                buf.append(c)
                i += 1
            tokens.append(("STR", "".join(buf)))
            continue
        if ch == "[":
            # Conditional token like [$WIN32] — skip
            end = text.find("]", i + 1)
            i = n if end == -1 else end + 1
            continue
        # Unquoted token
        start = i
        while i < n and text[i] not in ' \t\r\n{}"':
            if text[i] == "/" and i + 1 < n and text[i + 1] == "/":
                break
            i += 1
        tok = text[start:i]
        if tok:
            tokens.append(("STR", tok))
    return tokens


def parse_kv1(text: str) -> dict[str, Any]:
    """Parse Valve KeyValues1 text into nested dicts (merging duplicate dict blocks)."""
    tokens = _tokenize_kv1(text)
    pos = 0
    n = len(tokens)

    def parse_block() -> dict[str, Any]:
        nonlocal pos
        obj: dict[str, Any] = {}
        while pos < n:
            kind, val = tokens[pos]
            if kind == "RBRACE":
                pos += 1
                break
            if kind != "STR":
                pos += 1
                continue
            key = val
            pos += 1
            if pos >= n:
                break
            nkind, nval = tokens[pos]
            if nkind == "LBRACE":
                pos += 1
                sub = parse_block()
                if key in obj and isinstance(obj[key], dict):
                    obj[key].update(sub)
                else:
                    obj[key] = sub
            elif nkind == "STR":
                pos += 1
                obj[key] = nval
            elif nkind == "RBRACE":
                # Stray key without value before closing brace: consume RBRACE so parent block stays aligned.
                pos += 1
                break
        return obj

    return parse_block()
