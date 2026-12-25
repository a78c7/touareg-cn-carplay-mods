#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
"""
test_hap_e2e.py - 途锐 HomeKit 正式版全套端到端协议与车控逻辑自测 (23/23)
"""
import hashlib
import hmac
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

_USE_CRYPTOGRAPHY = False
if os.environ.get("FORCE_PURE_PY_CRYPTO") != "1":
    try:
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
        from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
        from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
        from cryptography.hazmat.primitives.kdf.hkdf import HKDF
        _USE_CRYPTOGRAPHY = True
    except ImportError:
        _USE_CRYPTOGRAPHY = False

if not _USE_CRYPTOGRAPHY:
    # 独立纯 Python 3 RFC 实现回退（RFC 5869 / 7539 / 7748 / 8032），零外部依赖，便于无 pip 环境的 macOS/Linux 直接实跑
    _P25519 = (1 << 255) - 19
    _L25519 = (1 << 252) + 27742317777372353535851937790883648493
    _ED_D = (-121665 * pow(121666, _P25519 - 2, _P25519)) % _P25519
    _ED_I = pow(2, (_P25519 - 1) // 4, _P25519)

    def _ed_recover_x(y: int, sign: int) -> int:
        if y >= _P25519:
            raise ValueError("y out of range")
        x2 = ((y * y - 1) * pow(_ED_D * y * y + 1, _P25519 - 2, _P25519)) % _P25519
        if x2 == 0:
            if sign:
                raise ValueError("invalid sign for x=0")
            return 0
        x = pow(x2, (_P25519 + 3) // 8, _P25519)
        if (x * x - x2) % _P25519 != 0:
            x = (x * _ED_I) % _P25519
        if (x * x - x2) % _P25519 != 0:
            raise ValueError("not a curve point")
        if (x & 1) != sign:
            x = _P25519 - x
        return x

    _ED_GY = (4 * pow(5, _P25519 - 2, _P25519)) % _P25519
    _ED_GX = _ed_recover_x(_ED_GY, 0)
    _ED_B = (_ED_GX, _ED_GY, 1, (_ED_GX * _ED_GY) % _P25519)
    _ED_ID = (0, 1, 1, 0)

    def _ed_add(p1, p2):
        x1, y1, z1, t1 = p1
        x2, y2, z2, t2 = p2
        a = ((y1 - x1) * (y2 - x2)) % _P25519
        b = ((y1 + x1) * (y2 + x2)) % _P25519
        c = (t1 * 2 * _ED_D * t2) % _P25519
        d = (z1 * 2 * z2) % _P25519
        e = (b - a) % _P25519
        f = (d - c) % _P25519
        g = (d + c) % _P25519
        h = (b + a) % _P25519
        return ((e * f) % _P25519, (g * h) % _P25519, (f * g) % _P25519, (e * h) % _P25519)

    def _ed_mul(pt, s: int):
        q = _ED_ID
        r = pt
        while s > 0:
            if s & 1:
                q = _ed_add(q, r)
            r = _ed_add(r, r)
            s >>= 1
        return q

    def _ed_encode(pt) -> bytes:
        x, y, z, _ = pt
        zi = pow(z, _P25519 - 2, _P25519)
        ax = (x * zi) % _P25519
        ay = (y * zi) % _P25519
        return (ay | ((ax & 1) << 255)).to_bytes(32, "little")

    def _ed_decode(b: bytes):
        if len(b) != 32:
            raise ValueError("bad Ed25519 point length")
        v = int.from_bytes(b, "little")
        sign = v >> 255
        y = v & ((1 << 255) - 1)
        x = _ed_recover_x(y, sign)
        return (x, y, 1, (x * y) % _P25519)

    def _x25519_scalarmult(scalar: bytes, u_bytes: bytes) -> bytes:
        k = bytearray(scalar)
        k[0] &= 248
        k[31] &= 127
        k[31] |= 64
        k_int = int.from_bytes(k, "little")
        ub = bytearray(u_bytes)
        ub[31] &= 127
        x1 = int.from_bytes(ub, "little") % _P25519
        x2, z2, x3, z3, swap = 1, 0, x1, 1, 0
        for t in range(254, -1, -1):
            kt = (k_int >> t) & 1
            swap ^= kt
            if swap:
                x2, x3 = x3, x2
                z2, z3 = z3, z2
            swap = kt
            a = (x2 + z2) % _P25519
            aa = (a * a) % _P25519
            b = (x2 - z2) % _P25519
            bb = (b * b) % _P25519
            e = (aa - bb) % _P25519
            c = (x3 + z3) % _P25519
            d = (x3 - z3) % _P25519
            da = (d * a) % _P25519
            cb = (c * b) % _P25519
            x3 = pow(da + cb, 2, _P25519)
            z3 = (x1 * pow(da - cb, 2, _P25519)) % _P25519
            x2 = (aa * bb) % _P25519
            z2 = (e * (aa + 121665 * e)) % _P25519
        if swap:
            x2, x3 = x3, x2
            z2, z3 = z3, z2
        return ((x2 * pow(z2, _P25519 - 2, _P25519)) % _P25519).to_bytes(32, "little")

    def _rotl32(v: int, c: int) -> int:
        return ((v << c) | (v >> (32 - c))) & 0xFFFFFFFF

    def _chacha20_block(key: bytes, counter: int, nonce: bytes) -> bytes:
        st = list(struct.unpack("<4I", b"expand 32-byte k"))
        st.extend(struct.unpack("<8I", key))
        st.append(counter & 0xFFFFFFFF)
        st.extend(struct.unpack("<3I", nonce))
        ws = list(st)
        for _ in range(10):
            for a, b, c, d in (
                (0, 4, 8, 12), (1, 5, 9, 13), (2, 6, 10, 14), (3, 7, 11, 15),
                (0, 5, 10, 15), (1, 6, 11, 12), (2, 7, 8, 13), (3, 4, 9, 14),
            ):
                ws[a] = (ws[a] + ws[b]) & 0xFFFFFFFF; ws[d] = _rotl32(ws[d] ^ ws[a], 16)
                ws[c] = (ws[c] + ws[d]) & 0xFFFFFFFF; ws[b] = _rotl32(ws[b] ^ ws[c], 12)
                ws[a] = (ws[a] + ws[b]) & 0xFFFFFFFF; ws[d] = _rotl32(ws[d] ^ ws[a], 8)
                ws[c] = (ws[c] + ws[d]) & 0xFFFFFFFF; ws[b] = _rotl32(ws[b] ^ ws[c], 7)
        return struct.pack("<16I", *(((ws[i] + st[i]) & 0xFFFFFFFF) for i in range(16)))

    def _chacha20_xor(key: bytes, counter: int, nonce: bytes, data: bytes) -> bytes:
        out = bytearray(len(data))
        for off in range(0, len(data), 64):
            ks = _chacha20_block(key, counter, nonce)
            counter += 1
            chunk = data[off:off + 64]
            for i, bv in enumerate(chunk):
                out[off + i] = bv ^ ks[i]
        return bytes(out)

    def _poly1305_mac(otk: bytes, msg: bytes) -> bytes:
        r = int.from_bytes(otk[:16], "little") & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
        s = int.from_bytes(otk[16:32], "little")
        p = (1 << 130) - 5
        acc = 0
        for off in range(0, len(msg), 16):
            blk = msg[off:off + 16]
            n = int.from_bytes(blk + b"\x01", "little")
            acc = ((acc + n) * r) % p
        return ((acc + s) & ((1 << 128) - 1)).to_bytes(16, "little")

    def _pad16(d: bytes) -> bytes:
        rem = len(d) % 16
        return b"" if rem == 0 else b"\x00" * (16 - rem)

    class serialization:
        class Encoding:
            Raw = "raw"
        class PublicFormat:
            Raw = "raw"

    class Ed25519PublicKey:
        def __init__(self, raw: bytes):
            self._raw = raw
            self._pt = _ed_decode(raw)

        @classmethod
        def from_public_bytes(cls, raw: bytes):
            return cls(raw)

        def public_bytes(self, _enc, _fmt) -> bytes:
            return self._raw

        def verify(self, signature: bytes, data: bytes):
            if len(signature) != 64:
                raise ValueError("Invalid signature length")
            r_bytes = signature[:32]
            s_val = int.from_bytes(signature[32:], "little")
            if s_val >= _L25519:
                raise ValueError("Invalid signature scalar")
            r_pt = _ed_decode(r_bytes)
            k = int.from_bytes(hashlib.sha512(r_bytes + self._raw + data).digest(), "little") % _L25519
            lhs = _ed_encode(_ed_mul(_ED_B, s_val))
            rhs = _ed_encode(_ed_add(r_pt, _ed_mul(self._pt, k)))
            if not hmac.compare_digest(lhs, rhs):
                raise ValueError("Ed25519 signature verification failed")

    class Ed25519PrivateKey:
        def __init__(self, seed: bytes):
            h = hashlib.sha512(seed).digest()
            a = bytearray(h[:32])
            a[0] &= 248
            a[31] &= 63
            a[31] |= 64
            self._a = int.from_bytes(a, "little")
            self._prefix = h[32:]
            self._pub = Ed25519PublicKey(_ed_encode(_ed_mul(_ED_B, self._a)))

        @classmethod
        def generate(cls):
            return cls(os.urandom(32))

        def public_key(self):
            return self._pub

        def sign(self, data: bytes) -> bytes:
            r = int.from_bytes(hashlib.sha512(self._prefix + data).digest(), "little") % _L25519
            r_bytes = _ed_encode(_ed_mul(_ED_B, r))
            k = int.from_bytes(hashlib.sha512(r_bytes + self._pub._raw + data).digest(), "little") % _L25519
            s = (r + k * self._a) % _L25519
            return r_bytes + s.to_bytes(32, "little")

    class X25519PublicKey:
        def __init__(self, raw: bytes):
            if len(raw) != 32:
                raise ValueError("Invalid X25519 key length")
            self._raw = raw

        @classmethod
        def from_public_bytes(cls, raw: bytes):
            return cls(raw)

        def public_bytes(self, _enc, _fmt) -> bytes:
            return self._raw

    class X25519PrivateKey:
        def __init__(self, raw: bytes):
            self._raw = raw
            self._pub = X25519PublicKey(_x25519_scalarmult(raw, bytes([9]) + bytes(31)))

        @classmethod
        def generate(cls):
            return cls(os.urandom(32))

        def public_key(self):
            return self._pub

        def exchange(self, peer_pub: X25519PublicKey) -> bytes:
            return _x25519_scalarmult(self._raw, peer_pub._raw)

    class ChaCha20Poly1305:
        def __init__(self, key: bytes):
            self._key = key

        def encrypt(self, nonce: bytes, data: bytes, aad: bytes) -> bytes:
            aad = aad or b""
            otk = _chacha20_block(self._key, 0, nonce)[:32]
            ct = _chacha20_xor(self._key, 1, nonce, data)
            mac_in = aad + _pad16(aad) + ct + _pad16(ct) + struct.pack("<QQ", len(aad), len(ct))
            return ct + _poly1305_mac(otk, mac_in)

        def decrypt(self, nonce: bytes, data: bytes, aad: bytes) -> bytes:
            aad = aad or b""
            if len(data) < 16:
                raise ValueError("Ciphertext too short")
            ct, tag = data[:-16], data[-16:]
            otk = _chacha20_block(self._key, 0, nonce)[:32]
            mac_in = aad + _pad16(aad) + ct + _pad16(ct) + struct.pack("<QQ", len(aad), len(ct))
            if not hmac.compare_digest(tag, _poly1305_mac(otk, mac_in)):
                raise ValueError("AEAD tag mismatch")
            return _chacha20_xor(self._key, 1, nonce, ct)

N_HEX = (
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD1"
    "29024E088A67CC74020BBEA63B139B22514A08798E3404DD"
    "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245"
    "E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3D"
    "C2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F"
    "83655D23DCA3AD961C62F356208552BB9ED529077096966D"
    "670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
    "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9"
    "DE2BCBF6955817183995497CEA956AE515D2261898FA0510"
    "15728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64"
    "ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7"
    "ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6B"
    "F12FFA06D98A0864D87602733EC86A64521F2B18177B200C"
    "BBE117577A615D6C770988C0BAD946E208E24FA074E5AB31"
    "43DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF"
)
N_INT = int(N_HEX, 16)
N_BYTES = bytes.fromhex(N_HEX)
G_INT = 5

TLV_METHOD, TLV_IDENTIFIER, TLV_SALT, TLV_PUBLIC_KEY = 0x00, 0x01, 0x02, 0x03
TLV_PROOF, TLV_ENCRYPTED_DATA, TLV_STATE, TLV_ERROR = 0x04, 0x05, 0x06, 0x07
TLV_SIGNATURE, TLV_PERMISSIONS = 0x0A, 0x0B


def sha512(d: bytes) -> bytes:
    return hashlib.sha512(d).digest()


def hkdf512(ikm: bytes, salt: bytes, info: bytes, length: int = 32) -> bytes:
    if _USE_CRYPTOGRAPHY:
        return HKDF(algorithm=hashes.SHA512(), length=length, salt=salt, info=info).derive(ikm)
    prk = hmac.new(salt, ikm, hashlib.sha512).digest()
    okm = bytearray()
    t = b""
    counter = 1
    while len(okm) < length:
        t = hmac.new(prk, t + info + bytes([counter]), hashlib.sha512).digest()
        okm.extend(t)
        counter += 1
    return bytes(okm[:length])


def tlv_encode(items) -> bytes:
    out = bytearray()
    for tag, val in items:
        if isinstance(val, int):
            val = bytes([val])
        if len(val) == 0:
            out.extend([tag, 0])
        else:
            for i in range(0, len(val), 255):
                ch = val[i:i + 255]
                out.extend([tag, len(ch)])
                out.extend(ch)
    return bytes(out)


def tlv_decode(data: bytes):
    res, pos, last = {}, 0, None
    while pos + 2 <= len(data):
        t, l = data[pos], data[pos + 1]
        v = data[pos + 2:pos + 2 + l]
        pos += 2 + l
        if t == last and t in res:
            res[t] += v
        elif t not in res:
            res[t] = v
        last = t
    return res


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        ch = sock.recv(n - len(buf))
        if not ch:
            raise ConnectionError(f"EOF {len(buf)}/{n}")
        buf.extend(ch)
    return bytes(buf)


class HapClient:
    def __init__(self, host: str, port: int):
        self.sock = socket.create_connection((host, port), timeout=5.0)
        self.encrypted = False
        self.tx_key = self.rx_key = None
        self.tx_cnt = self.rx_cnt = 0
        self.dec_buf = bytearray()

    def close(self):
        self.sock.close()

    def _send_raw(self, data: bytes):
        if not self.encrypted:
            self.sock.sendall(data)
            return
        aead = ChaCha20Poly1305(self.tx_key)
        for i in range(0, len(data), 1024):
            ch = data[i:i + 1024]
            aad = struct.pack("<H", len(ch))
            nonce = b"\x00\x00\x00\x00" + struct.pack("<Q", self.tx_cnt)
            self.tx_cnt += 1
            self.sock.sendall(aad + aead.encrypt(nonce, ch, aad))

    def _recv_more(self):
        if not self.encrypted:
            ch = self.sock.recv(4096)
            if not ch:
                raise ConnectionError("EOF plaintext")
            self.dec_buf.extend(ch)
            return
        aad = recv_exact(self.sock, 2)
        flen = struct.unpack("<H", aad)[0]
        ct = recv_exact(self.sock, flen + 16)
        nonce = b"\x00\x00\x00\x00" + struct.pack("<Q", self.rx_cnt)
        self.rx_cnt += 1
        self.dec_buf.extend(ChaCha20Poly1305(self.rx_key).decrypt(nonce, ct, aad))

    def request(self, method: str, path: str, body: bytes = b"", content_type: str = "application/hap+json"):
        hdr = f"{method} {path} HTTP/1.1\r\nHost: touareg-hk.local\r\n"
        if body:
            hdr += f"Content-Type: {content_type}\r\nContent-Length: {len(body)}\r\n"
        hdr += "\r\n"
        self._send_raw(hdr.encode("ascii") + body)

        while b"\r\n\r\n" not in self.dec_buf:
            self._recv_more()
        sep = self.dec_buf.index(b"\r\n\r\n")
        raw_hdr = bytes(self.dec_buf[:sep]).decode("ascii")
        del self.dec_buf[:sep + 4]
        lines = raw_hdr.split("\r\n")
        sc = int(lines[0].split()[1])
        cl = 0
        for ln in lines[1:]:
            if ln.lower().startswith("content-length:"):
                cl = int(ln.split(":", 1)[1].strip())
        while len(self.dec_buf) < cl:
            self._recv_more()
        rb = bytes(self.dec_buf[:cl])
        del self.dec_buf[:cl]
        return sc, rb


    def recv_event(self, timeout: float = 3.0):
        old_t = self.sock.gettimeout()
        self.sock.settimeout(timeout)
        try:
            while b"\r\n\r\n" not in self.dec_buf:
                self._recv_more()
            sep = self.dec_buf.index(b"\r\n\r\n")
            raw_hdr = bytes(self.dec_buf[:sep]).decode("ascii")
            del self.dec_buf[:sep + 4]
            lines = raw_hdr.split("\r\n")
            cl = 0
            for ln in lines[1:]:
                if ln.lower().startswith("content-length:"):
                    cl = int(ln.split(":", 1)[1].strip())
            while len(self.dec_buf) < cl:
                self._recv_more()
            rb = bytes(self.dec_buf[:cl])
            del self.dec_buf[:cl]
            return lines[0], rb
        finally:
            self.sock.settimeout(old_t)


def do_pair_setup(port, pin, ios_id, ios_sk, expect_fail=False):
    cli = HapClient("127.0.0.1", port)
    try:
        st, rb = cli.request("POST", "/pair-setup", tlv_encode([(TLV_STATE, 1), (TLV_METHOD, 0)]), "application/pairing+tlv8")
        assert st == 200
        m2 = tlv_decode(rb)
        B_bytes, salt = m2[TLV_PUBLIC_KEY], m2[TLV_SALT]
        B_int = int.from_bytes(B_bytes, "big")
        a_int = int.from_bytes(os.urandom(32), "big")
        A_bytes = pow(G_INT, a_int, N_INT).to_bytes(384, "big")
        x_int = int.from_bytes(sha512(salt + sha512(f"Pair-Setup:{pin}".encode())), "big")
        k_int = int.from_bytes(sha512(N_BYTES + G_INT.to_bytes(384, "big")), "big")
        u_int = int.from_bytes(sha512(A_bytes + B_bytes), "big")
        base = (B_int - (k_int * pow(G_INT, x_int, N_INT)) % N_INT) % N_INT
        S_strip = pow(base, a_int + u_int * x_int, N_INT).to_bytes(384, "big").lstrip(b"\x00")
        K = sha512(S_strip)
        h_ng = bytes(x ^ y for x, y in zip(sha512(N_BYTES), sha512(b"\x05")))
        M1 = sha512(h_ng + sha512(b"Pair-Setup") + salt + A_bytes.lstrip(b"\x00") + B_bytes.lstrip(b"\x00") + K)
        exp_M2 = sha512(A_bytes + M1 + K)

        st, rb = cli.request("POST", "/pair-setup",
                             tlv_encode([(TLV_STATE, 3), (TLV_PUBLIC_KEY, A_bytes), (TLV_PROOF, M1)]),
                             "application/pairing+tlv8")
        m4 = tlv_decode(rb)
        if expect_fail:
            assert m4.get(TLV_ERROR) == b"\x02"
            return None
        assert m4[TLV_PROOF] == exp_M2

        sess_key = hkdf512(K, b"Pair-Setup-Encrypt-Salt", b"Pair-Setup-Encrypt-Info")
        ios_x = hkdf512(K, b"Pair-Setup-Controller-Sign-Salt", b"Pair-Setup-Controller-Sign-Info")
        ios_pk = ios_sk.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
        ios_sig = ios_sk.sign(ios_x + ios_id.encode() + ios_pk)
        sub_m5 = tlv_encode([(TLV_IDENTIFIER, ios_id.encode()), (TLV_PUBLIC_KEY, ios_pk), (TLV_SIGNATURE, ios_sig)])
        enc_m5 = ChaCha20Poly1305(sess_key).encrypt(b"\x00\x00\x00\x00PS-Msg05", sub_m5, b"")
        st, rb = cli.request("POST", "/pair-setup",
                             tlv_encode([(TLV_STATE, 5), (TLV_ENCRYPTED_DATA, enc_m5)]), "application/pairing+tlv8")
        m6 = tlv_decode(rb)
        sub_m6 = tlv_decode(ChaCha20Poly1305(sess_key).decrypt(b"\x00\x00\x00\x00PS-Msg06", m6[TLV_ENCRYPTED_DATA], b""))
        acc_id, acc_pk, acc_sig = sub_m6[TLV_IDENTIFIER], sub_m6[TLV_PUBLIC_KEY], sub_m6[TLV_SIGNATURE]
        acc_x = hkdf512(K, b"Pair-Setup-Accessory-Sign-Salt", b"Pair-Setup-Accessory-Sign-Info")
        Ed25519PublicKey.from_public_bytes(acc_pk).verify(acc_sig, acc_x + acc_id + acc_pk)
        return acc_id.decode(), acc_pk
    finally:
        cli.close()


def do_pair_verify(port, ios_id, ios_sk, acc_id, acc_pk):
    cli = HapClient("127.0.0.1", port)
    c_sk = X25519PrivateKey.generate()
    c_pk = c_sk.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    st, rb = cli.request("POST", "/pair-verify", tlv_encode([(TLV_STATE, 1), (TLV_PUBLIC_KEY, c_pk)]), "application/pairing+tlv8")
    m2 = tlv_decode(rb)
    a_pk = m2[TLV_PUBLIC_KEY]
    shared = c_sk.exchange(X25519PublicKey.from_public_bytes(a_pk))
    pv_key = hkdf512(shared, b"Pair-Verify-Encrypt-Salt", b"Pair-Verify-Encrypt-Info")
    sub_m2 = tlv_decode(ChaCha20Poly1305(pv_key).decrypt(b"\x00\x00\x00\x00PV-Msg02", m2[TLV_ENCRYPTED_DATA], b""))
    Ed25519PublicKey.from_public_bytes(acc_pk).verify(sub_m2[TLV_SIGNATURE], a_pk + acc_id.encode() + c_pk)
    ios_sig = ios_sk.sign(c_pk + ios_id.encode() + a_pk)
    enc_m3 = ChaCha20Poly1305(pv_key).encrypt(b"\x00\x00\x00\x00PV-Msg03",
                                              tlv_encode([(TLV_IDENTIFIER, ios_id.encode()), (TLV_SIGNATURE, ios_sig)]), b"")
    st, rb = cli.request("POST", "/pair-verify", tlv_encode([(TLV_STATE, 3), (TLV_ENCRYPTED_DATA, enc_m3)]), "application/pairing+tlv8")
    assert st == 200 and tlv_decode(rb)[TLV_STATE] == b"\x04"
    cli.tx_key = hkdf512(shared, b"Control-Salt", b"Control-Write-Encryption-Key")
    cli.rx_key = hkdf512(shared, b"Control-Salt", b"Control-Read-Encryption-Key")
    cli.encrypted = True
    return cli


def wait_tcp_ready(port: int, timeout: float = 8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=0.3)
            s.close()
            return
        except OSError:
            time.sleep(0.05)
    raise TimeoutError(f"vw_homekit failed to listen on 127.0.0.1:{port} within {timeout}s")


def main():
    binary = sys.argv[1]
    port = 17102
    pin = "202-61-129"
    state_file = tempfile.mktemp(prefix="vwhk_s3_", suffix=".dat")

    def spawn():
        return subprocess.Popen(
            [binary, "--iface", "none", "--bind", "127.0.0.1", "--port", str(port),
             "--state", state_file, "--pin", pin, "--mock"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
        )

    proc = spawn()
    try:
        wait_tcp_ready(port)
        ios_id = "TEST-IPHONE-01"
        ios_sk = Ed25519PrivateKey.generate()

        print("[1/21] 错误配对码拦截 ...")
        do_pair_setup(port, "999-99-999", ios_id, ios_sk, expect_fail=True)

        print("[2/21] 完整 Pair-Setup (M1~M6) ...")
        acc_id, acc_pk = do_pair_setup(port, pin, ios_id, ios_sk)

        print("[3/21] Pair-Verify + dynbuf 多帧 GET /accessories (26 配件结构 & UUID 合规 & 禁锁类) ...")
        cli = do_pair_verify(port, ios_id, ios_sk, acc_id, acc_pk)
        st, body = cli.request("GET", "/accessories")
        assert st == 200 and len(body) > 13000, f"Unexpected /accessories size={len(body)}"
        db = json.loads(body.decode("utf-8"))
        aids = [a["aid"] for a in db["accessories"]]
        expected_aids = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
                         15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
                         30, 31, 32, 33, 34, 35]
        assert aids == expected_aids, f"Unexpected aids: {aids}"
        for a in db["accessories"]:
            for s in a["services"]:
                assert not s["type"].startswith("0"), f"Leading zero service UUID: {s['type']}"
                assert s["type"] != "45", "LockMechanism (45) must NOT be exposed!"
                for ch in s["characteristics"]:
                    assert not ch["type"].startswith("0"), f"Leading zero char UUID: {ch['type']}"

        print("[4/21] 全部元数据 GET /characteristics 返回 200 (无 207) ...")
        st, rb = cli.request("GET", "/characteristics?id=1.5,1.7,1.9,2.5,2.9,3.5,3.9,5.5,6.9,7.5,12.9")
        assert st == 200, f"Expected 200, got {st}: {rb}"

        print("[5/21] PUT /prepare (Siri 恒温器 Timed Write) ...")
        st, rb = cli.request("PUT", "/prepare", json.dumps({"ttl": 5000, "pid": 123456789}).encode())
        assert st == 200 and json.loads(rb.decode())["status"] == 0

        print("[6/21] 主驾/副驾双区空调独立设温 + 开关 (带 pid) ...")
        st, _ = cli.request("PUT", "/characteristics", json.dumps({
            "pid": 123456789,
            "characteristics": [
                {"aid": 3, "iid": 13, "value": 23.5},
                {"aid": 5, "iid": 13, "value": 26.0},
            ]
        }).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=3.13,5.13,3.11,5.11")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert abs(ch[(3, 13)] - 23.5) < 0.01 and abs(ch[(5, 13)] - 26.0) < 0.01

        print("[7/21] 座椅加热：不说档位直接打开 -> 默认 3 档最大 (100%) ...")
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 2, "iid": 10, "value": True}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(2, 10)] is True and ch[(2, 11)] == 100

        print("[8/21] 座椅加热：minStep=1、Siri 直传 1/2/3 档 & 相对调低/调高 + On=1&spd=0 防误关 ...")
        # 校验 /accessories 元数据 minStep 均为标准百分比步长 1（杜绝 minStep=33/14 把 1/2/3 档归零）
        for a in db["accessories"]:
            if a["aid"] in (2, 6, 7, 8, 12):
                spd_c = [c for c in a["services"][1]["characteristics"] if c["iid"] == 11][0]
                assert spd_c["minStep"] == 1, f"aid {a['aid']} minStep={spd_c['minStep']}"
        for spd, exp in [(66, 66), (33, 33), (58, 66), (92, 100),
                         (1, 33), (2, 66), (3, 100), (1, 33), (3, 100), (2, 66),
                         (4, 33), (34, 33), (35, 66), (75, 66), (76, 100), (35, 33)]:
            st, _ = cli.request("PUT", "/characteristics",
                                json.dumps({"characteristics": [{"aid": 2, "iid": 11, "value": spd}]}).encode())
            assert st == 204
            st, rb = cli.request("GET", "/characteristics?id=2.11")
            got = json.loads(rb.decode())["characteristics"][0]["value"]
            assert got == exp, f"spd={spd} expected {exp}, got {got}"

        # Siri 同包 On=1 + RotationSpeed=0.0 防误关回归：
        # 1) 当前 2 档 (66%) 时收到 On=1 + spd=0.0 -> 必须保持 2 档（绝不关掉）
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 2, "iid": 11, "value": 66}]}).encode())
        assert st == 204
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 2, "iid": 10, "value": True},
            {"aid": 2, "iid": 11, "value": 0.0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
        ch2 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch2[(2, 10)] is True and ch2[(2, 11)] == 66, f"SEAT3 On=1+spd=0 from lvl2 failed: {ch2}"
        # 2) On=0 仍然干净关闭到 0 档
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 2, "iid": 10, "value": False}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
        ch2 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch2[(2, 10)] is False and ch2[(2, 11)] == 0, f"SEAT3 On=0 failed: {ch2}"
        # 3) 当前 0 档时收到 On=1 + spd=0.0（含反序 spd 在前）-> 必须打开到默认 3 档 (100%)
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 2, "iid": 11, "value": 0.0},
            {"aid": 2, "iid": 10, "value": True},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
        ch2 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch2[(2, 10)] is True and ch2[(2, 11)] == 100, f"SEAT3 On=1+spd=0 from lvl0 failed: {ch2}"
        # 4) 仅滑块拉到 spd=0.0（不带 On=1）-> 仍然干净关闭到 0 档
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 2, "iid": 11, "value": 0.0}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
        ch2 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch2[(2, 10)] is False and ch2[(2, 11)] == 0, f"SEAT3 spd=0 without On failed: {ch2}"

        # 3 档相对步进防粘连回归（#14-5，同 pct_to_seat3_level 逻辑覆盖座椅与方向盘加热）：
        # 3 档(100%) 下 Siri 说“调低一点”发 85% -> 必须降到 2 档(66%)；
        # 2 档下发 45% -> 降到 1 档(33%)；1 档下 Siri 说“调高一点”发 45% -> 必须升到 2 档(66%)；
        # 100% -> 3 档；0% -> 0 档关闭。
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 2, "iid": 10, "value": True}]}).encode())
        assert st == 204
        for spd, exp_on, exp_pct in [(85, True, 66), (45, True, 33), (45, True, 66), (100, True, 100), (0, False, 0)]:
            st, _ = cli.request("PUT", "/characteristics",
                                json.dumps({"characteristics": [{"aid": 2, "iid": 11, "value": spd}]}).encode())
            assert st == 204
            st, rb = cli.request("GET", "/characteristics?id=2.10,2.11")
            ch2 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
            assert ch2[(2, 10)] is exp_on and ch2[(2, 11)] == exp_pct, \
                f"3-step aid=2 spd={spd} expected ({exp_on},{exp_pct}), got {ch2}"

        print("[9/21] 副驾座椅加热 & 主副驾座椅通风：同包 On+Speed (双顺序无冲突) ...")
        # 顺序 A: Speed 在前，On=true 在后（不能被默认最大覆盖成 3 档！）
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 6, "iid": 11, "value": 33},
            {"aid": 6, "iid": 10, "value": True},
            {"aid": 7, "iid": 10, "value": True}, # 主驾通风只说打开 -> 默认最大 100%
            {"aid": 8, "iid": 10, "value": True},
            {"aid": 8, "iid": 11, "value": 50},   # 副驾通风中档 -> 66%
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=6.11,7.11,8.11")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(6, 11)] == 33 and ch[(7, 11)] == 100 and ch[(8, 11)] == 66
        # 全部其余座椅加热/通风配件 (aid=6/7/8) 收到 On=1 + spd=0.0 时均不得误关，保持原档位
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 6, "iid": 10, "value": True}, {"aid": 6, "iid": 11, "value": 0.0},
            {"aid": 7, "iid": 10, "value": True}, {"aid": 7, "iid": 11, "value": 0.0},
            {"aid": 8, "iid": 10, "value": True}, {"aid": 8, "iid": 11, "value": 0.0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=6.10,6.11,7.10,7.11,8.10,8.11")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(6, 10)] is True and ch[(6, 11)] == 33 and ch[(7, 10)] is True and ch[(7, 11)] == 100 and ch[(8, 10)] is True and ch[(8, 11)] == 66, \
            f"SEAT3 aids 6/7/8 On=1+spd=0 regression failed: {ch}"

        print("[10/21] 空调风速 (1~7档) + 全部开关 (前后除雾/内循环/空气净化/独立空调制冷 A/C) ...")
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 12, "iid": 11, "value": 100},
            {"aid": 4, "iid": 10, "value": True},
            {"aid": 9, "iid": 10, "value": True},
            {"aid": 10, "iid": 10, "value": True},
            {"aid": 11, "iid": 10, "value": True},
            {"aid": 35, "iid": 10, "value": False},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=12.11,4.10,9.10,10.10,11.10,35.10,35.5,3.11,5.11")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(12, 11)] == 100 and ch[(4, 10)] and ch[(9, 10)] and ch[(10, 10)] and ch[(11, 10)]
        # Issue #14: 关闭独立空调制冷 (aid=35) 时只关压缩机，主副驾空调(aid=3/5)必须保持开启！
        assert ch[(35, 10)] is False and ch[(35, 5)] == "空调制冷" and ch[(3, 11)] == 3 and ch[(5, 11)] == 3, \
            f"AC switch decoupled check failed: {ch}"
        # 再单独开启 A/C 压缩机
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [{"aid": 35, "iid": 10, "value": True}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=35.10")
        assert json.loads(rb.decode())["characteristics"][0]["value"] is True

        # ACC_ACFAN (aid=12) Siri 同包 On=1 + RotationSpeed=0.0 防误关回归：
        # 1) 空调开启 7 档 (100%) 时收到 On=1 + spd=0.0 -> 绝不能关掉空调或把风速归零！
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 12, "iid": 10, "value": True},
            {"aid": 12, "iid": 11, "value": 0.0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=12.10,12.11,3.11,5.11")
        ch_fan = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_fan[(12, 10)] is True and ch_fan[(12, 11)] == 100 and ch_fan[(3, 11)] == 3 and ch_fan[(5, 11)] == 3, \
            f"ACFAN On=1+spd=0 killed AC: {ch_fan}"
        # 2) 仅 spd=0.0（不带 On=1）仍可干净关闭空调，随后在关闭状态下收到 On=1 + spd=0.0 应重新打开 hvac_on=1
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 12, "iid": 11, "value": 0.0}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=12.10,3.11")
        ch_fan = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_fan[(12, 10)] is False and ch_fan[(3, 11)] == 0, f"ACFAN spd=0 without On did not turn off: {ch_fan}"
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 12, "iid": 10, "value": True},
            {"aid": 12, "iid": 11, "value": 0.0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=3.11,5.11")
        ch_fan = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_fan[(3, 11)] == 3 and ch_fan[(5, 11)] == 3, f"ACFAN On=1+spd=0 from off did not enable HVAC: {ch_fan}"
        # 恢复满档供后续用例使用
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 12, "iid": 11, "value": 100}]}).encode())
        assert st == 204

        print("[11/21] v2.0 氛围灯 (On/Brightness/Hue/Sat) + 新增 8 个扩展开关读写 ...")
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 15, "iid": 10, "value": True},
            {"aid": 15, "iid": 11, "value": 85},
            {"aid": 15, "iid": 12, "value": 28.0},
            {"aid": 15, "iid": 13, "value": 92.0},
            {"aid": 16, "iid": 10, "value": True},   # 主驾按摩
            {"aid": 17, "iid": 10, "value": True},   # 副驾按摩
            {"aid": 18, "iid": 10, "value": True},   # 运动模式
            {"aid": 20, "iid": 10, "value": True},   # 空气悬挂最高
            {"aid": 21, "iid": 10, "value": False},  # 启停开关 (正向极性: false=关闭自动启停)
            {"aid": 22, "iid": 10, "value": True},   # 抬头显示
            {"aid": 23, "iid": 10, "value": True},   # 抬头显示雪地
            {"aid": 29, "iid": 10, "value": True},   # 空气悬挂最低
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=15.10,15.11,15.12,15.13,16.10,17.10,18.10,19.10,20.10,21.10,22.10,23.10,29.10,20.5,21.5,23.5,29.5")
        assert st == 200, f"GET ext chars failed: {st} {rb}"
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(15, 10)] is True and ch[(15, 11)] == 85
        assert abs(ch[(15, 12)] - 28.0) < 0.2 and abs(ch[(15, 13)] - 92.0) < 0.2
        # 氛围灯 On=1 + Brightness=0 防误关（保持 85%）；单独 Brightness=0 仍正常关灯；关灯态 On=1 + Brightness=0 恢复亮灯
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 15, "iid": 10, "value": True},
            {"aid": 15, "iid": 11, "value": 0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=15.10,15.11")
        ch_amb = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_amb[(15, 10)] is True and ch_amb[(15, 11)] == 85, f"Ambient On=1+br=0 turned off: {ch_amb}"
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 15, "iid": 11, "value": 0}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=15.10,15.11")
        ch_amb = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_amb[(15, 10)] is False and ch_amb[(15, 11)] == 0, f"Ambient br=0 without On failed: {ch_amb}"
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 15, "iid": 10, "value": True},
            {"aid": 15, "iid": 11, "value": 0},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=15.10,15.11")
        ch_amb = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch_amb[(15, 10)] is True and ch_amb[(15, 11)] == 70, f"Ambient On=1+br=0 from off failed: {ch_amb}"
        st, _ = cli.request("PUT", "/characteristics",
                            json.dumps({"characteristics": [{"aid": 15, "iid": 11, "value": 85}]}).encode())
        assert st == 204
        assert ch[(16, 10)] is True and ch[(17, 10)] is True
        assert ch[(18, 10)] is True and ch[(19, 10)] is False
        assert ch[(20, 10)] is True and ch[(21, 10)] is False and ch[(22, 10)] is True and ch[(23, 10)] is True and ch[(29, 10)] is True
        assert ch[(20, 5)] == "空气悬挂最高" and ch[(21, 5)] == "启停开关" and ch[(23, 5)] == "抬头显示雪地" and ch[(29, 5)] == "空气悬挂最低", \
            f"Unexpected names: {ch[(20,5)]}/{ch[(21,5)]}/{ch[(23,5)]}/{ch[(29,5)]}"
        # 再把自动启停打开回 true 验证双向正向极性
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [{"aid": 21, "iid": 10, "value": True}]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=21.10")
        assert json.loads(rb.decode())["characteristics"][0]["value"] is True

        # 切换到越野模式时运动模式应自动联动为 false；再测全部 7 种驾驶模式互斥（舒适/雪地/标准）
        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 19, "iid": 10, "value": True},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=18.10,19.10,30.10,31.10,32.10,33.10,34.10")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(18, 10)] is False and ch[(19, 10)] is True and ch[(31, 10)] is False

        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 31, "iid": 10, "value": True},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=18.10,19.10,30.10,31.10,32.10,33.10,34.10,30.5,31.5,32.5,33.5,34.5")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(31, 10)] is True and ch[(19, 10)] is False and ch[(30, 10)] is False and ch[(32, 10)] is False
        assert ch[(30, 5)] == "经济驾驶" and ch[(31, 5)] == "舒适驾驶" and ch[(32, 5)] == "标准驾驶" and ch[(33, 5)] == "雪地驾驶" and ch[(34, 5)] == "个性驾驶"

        st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
            {"aid": 33, "iid": 10, "value": True},
        ]}).encode())
        assert st == 204
        st, rb = cli.request("GET", "/characteristics?id=31.10,33.10")
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert ch[(31, 10)] is False and ch[(33, 10)] is True

        print("[12/21] v2.0 五大只读传感器读取 (车内温/车外温/机油温/剩余油量/驻车状态) ...")
        st, rb = cli.request("GET", "/characteristics?id=24.10,25.10,26.10,27.10,28.10")
        assert st == 200, f"GET sensors failed: {st} {rb}"
        ch = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rb.decode())["characteristics"]}
        assert 15.0 <= ch[(24, 10)] <= 35.0
        assert -40.0 <= ch[(25, 10)] <= 60.0
        assert 0.0 <= ch[(26, 10)] <= 160.0
        assert 0 <= ch[(27, 10)] <= 100
        assert ch[(28, 10)] in (0, 1)

        print("[13/21] HAP R2 EVENT/1.0 200 OK 加密事件订阅与跨连接实时推送验证 ...")
        cli_sub = do_pair_verify(port, ios_id, ios_sk, acc_id, acc_pk)
        try:
            st, _ = cli_sub.request("PUT", "/characteristics", json.dumps({"characteristics": [
                {"aid": 15, "iid": 11, "ev": True},
                {"aid": 18, "iid": 10, "ev": True},
                {"aid": 21, "iid": 10, "ev": True},
                {"aid": 35, "iid": 10, "ev": True},
            ]}).encode())
            assert st == 204
            # cli 写入变更（含 aid=21 自动启停正向极性 True -> False 与 aid=35 空调制冷 True -> False），cli_sub 必须实时收到加密 EVENT/1.0 200 OK 推送！
            st, _ = cli.request("PUT", "/characteristics", json.dumps({"characteristics": [
                {"aid": 15, "iid": 11, "value": 42},
                {"aid": 18, "iid": 10, "value": True},
                {"aid": 21, "iid": 10, "value": False},
                {"aid": 35, "iid": 10, "value": False},
            ]}).encode())
            assert st == 204
            ev_line, ev_body = cli_sub.recv_event(timeout=3.0)
            assert ev_line.startswith("EVENT/1.0 200 OK"), f"Bad event header: {ev_line}"
            ev_chars = {(x["aid"], x["iid"]): x["value"] for x in json.loads(ev_body.decode())["characteristics"]}
            assert ev_chars.get((15, 11)) == 42, f"Missing/wrong ambient brightness event: {ev_chars}"
            assert ev_chars.get((18, 10)) is True, f"Missing/wrong sport mode event: {ev_chars}"
            assert ev_chars.get((21, 10)) is False, f"Missing/wrong start-stop positive polarity event: {ev_chars}"
            assert ev_chars.get((35, 10)) is False, f"Missing/wrong AC switch event: {ev_chars}"
        finally:
            cli_sub.close()

        print("[14/21] 重启持久化：保留配对且可直接 Pair-Verify ...")
        cli.close()
        proc.terminate()
        proc.wait(timeout=3)
        proc = spawn()
        wait_tcp_ready(port)
        cli2 = do_pair_verify(port, ios_id, ios_sk, acc_id, acc_pk)
        st, _ = cli2.request("GET", "/characteristics?id=2.10,5.13,15.11,24.10,28.10")
        assert st == 200

        print("[15/21] 模拟旧版 v1 / v2 / v3 state.dat 升级 -> 自动无损升至 v4 (schema_rev=8) 并强制 c# 刷新且保留配对 ...")
        cli2.close()
        proc.terminate()
        proc.wait(timeout=3)
        # 1) 验证当前 v4 布局并降写回真实 v1 布局（ver=1, c#=3, 去掉末尾 12B cap_mask_lo/hi + schema_rev）
        with open(state_file, "rb") as sf:
            raw_sf = bytearray(sf.read())
        magic, ver, old_cn, npair = struct.unpack_from("<IIII", raw_sf, 0)
        schema_rev = struct.unpack_from("<I", raw_sf, len(raw_sf) - 4)[0]
        assert magic == 0x5657484B and ver == 4 and old_cn == 8 and schema_rev == 8 and npair == 1, \
            f"Unexpected v4 state header: magic={hex(magic)} ver={ver} c#={old_cn} rev={schema_rev} pair={npair}"
        v1_sf = bytearray(raw_sf[:-12])
        struct.pack_into("<I", v1_sf, 4, 1)  # version = 1
        struct.pack_into("<I", v1_sf, 8, 3)  # config_num = 3
        with open(state_file, "wb") as sf:
            sf.write(v1_sf)
        proc = spawn()
        wait_tcp_ready(port)
        with open(state_file, "rb") as sf:
            upgraded_raw = sf.read()
        _, ver2, upgraded_cn, npair2 = struct.unpack_from("<IIII", upgraded_raw, 0)
        rev2 = struct.unpack_from("<I", upgraded_raw, len(upgraded_raw) - 4)[0]
        assert ver2 == 4 and upgraded_cn == 8 and rev2 == 8 and npair2 == 1 and len(upgraded_raw) == len(raw_sf), \
            f"Expected v4/c#=8/rev=8/1 pairing after v1 upgrade, got ver={ver2} c#={upgraded_cn} rev={rev2} pair={npair2} len={len(upgraded_raw)}"
        # 2) 验证真实 v2 state.dat（ver=2, c#=19, 4B cap_mask）迁移至 v4 时自动 c#++ (19->20) 以刷新 minStep:1 且保留配对
        proc.terminate()
        proc.wait(timeout=3)
        v2_sf = bytearray(raw_sf[:-8])
        struct.pack_into("<I", v2_sf, 4, 2)   # version = 2
        struct.pack_into("<I", v2_sf, 8, 19)  # config_num = 19
        with open(state_file, "wb") as sf:
            sf.write(v2_sf)
        proc = spawn()
        wait_tcp_ready(port)
        with open(state_file, "rb") as sf:
            up_v2 = sf.read()
        _, ver_v2, cn_v2, np_v2 = struct.unpack_from("<IIII", up_v2, 0)
        rev_v2 = struct.unpack_from("<I", up_v2, len(up_v2) - 4)[0]
        assert ver_v2 == 4 and cn_v2 == 20 and rev_v2 == 8 and np_v2 == 1, \
            f"Expected v2(c#=19)->v4(c#=20,rev=8), got ver={ver_v2} c#={cn_v2} rev={rev_v2} pair={np_v2}"
        # 3) 验证真实 v3 state.dat（ver=3, c#=11, 8B cap_mask）迁移至 v4 时强制 c#++ (11->12)，再次重启不再重复递增
        proc.terminate()
        proc.wait(timeout=3)
        v3_sf = bytearray(raw_sf[:-4])
        struct.pack_into("<I", v3_sf, 4, 3)   # version = 3
        struct.pack_into("<I", v3_sf, 8, 11)  # config_num = 11 (already >= 8)
        with open(state_file, "wb") as sf:
            sf.write(v3_sf)
        proc = spawn()
        wait_tcp_ready(port)
        with open(state_file, "rb") as sf:
            up_v3 = sf.read()
        _, ver_v3, cn_v3, np_v3 = struct.unpack_from("<IIII", up_v3, 0)
        rev_v3 = struct.unpack_from("<I", up_v3, len(up_v3) - 4)[0]
        assert ver_v3 == 4 and cn_v3 == 12 and rev_v3 == 8 and np_v3 == 1, \
            f"Expected v3(c#=11)->v4(c#=12,rev=8), got ver={ver_v3} c#={cn_v3} rev={rev_v3} pair={np_v3}"
        proc.terminate()
        proc.wait(timeout=3)
        proc = spawn()
        wait_tcp_ready(port)
        with open(state_file, "rb") as sf:
            re_v4 = sf.read()
        _, ver_re, cn_re, np_re = struct.unpack_from("<IIII", re_v4, 0)
        assert ver_re == 4 and cn_re == 12 and np_re == 1, \
            f"v4 restart must keep c#=12 idempotent, got ver={ver_re} c#={cn_re} pair={np_re}"
        cli2 = do_pair_verify(port, ios_id, ios_sk, acc_id, acc_pk)
        st, _ = cli2.request("GET", "/accessories")
        assert st == 200

        print("[16/21] Remove-Pairing 清空后可重新配对 ...")
        st, rb = cli2.request("POST", "/pairings", tlv_encode([
            (TLV_STATE, 1), (TLV_METHOD, 4), (TLV_IDENTIFIER, ios_id.encode())
        ]), "application/pairing+tlv8")
        assert st == 200 and TLV_ERROR not in tlv_decode(rb)
        cli2.close()
        do_pair_setup(port, pin, "REPAIR-IPHONE", Ed25519PrivateKey.generate())

        print("\n✅ 16/16 HAP R2 v2.0 加密/全车配件/dynbuf/EVENT/c#自增用例全部通过，继续执行 mDNS 回归 ...")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()
        if os.path.exists(state_file):
            os.remove(state_file)

    run_mdns_regression_tests(binary, pin)
    run_low_trim_backend_tests(binary, pin)
    run_pair_lockout_tests(binary, pin)
    run_hardening_regression_tests(binary, pin)
    run_pairing_removal_tests(binary)
    run_admin_demotion_and_bcm1_tests(binary)
    print("\n✅ ALL 30/30 PRODUCTION HAP R2 v2.4 + HARDENING (CL OVERFLOW / R-FLAG / SLOW-CLIENT TIMEOUT) + ADMIN DEMOTION / PERM BITMASK / BCM1 V6 + PAIR-SETUP COOLDOWN + 7-MODE + LOW-TRIM FILTER + LATCH + EVENT + MDNS SELF-HEAL TESTS PASSED!")


def build_dns_ptr_query(name: str, txid: int = 0x4242, unicast_qu: bool = True) -> bytes:
    out = bytearray()
    out += struct.pack("!HHHHHH", txid, 0x0000, 1, 0, 0, 0)
    for label in name.strip(".").split("."):
        b = label.encode("ascii")
        out.append(len(b))
        out += b
    out.append(0)
    qclass = 0x8001 if unicast_qu else 0x0001
    out += struct.pack("!HH", 12, qclass)  # PTR
    return bytes(out)


def pick_test_ipv4_iface():
    """选出本机真实物理 UP 的 IPv4 网卡（兼容 Linux ip 与 macOS ifconfig，排除虚拟隔离桥）用于实测 mDNS。"""
    candidates = []
    try:
        out = subprocess.check_output(["ip", "-o", "-4", "addr", "show", "up"], text=True)
        for line in out.splitlines():
            parts = line.split()
            if len(parts) >= 4:
                ifname = parts[1]
                ip_str = parts[3].split("/")[0]
                if ifname.startswith(("br-", "docker", "veth", "tailscale", "virbr")):
                    continue
                prio = 0 if ifname.startswith(("eth", "ens", "enp")) else (2 if ifname == "lo" else 1)
                candidates.append((prio, ifname, ip_str))
    except FileNotFoundError:
        out = subprocess.check_output(["ifconfig"], text=True)
        cur_if = None
        cur_up = False
        for line in out.splitlines():
            m = re.match(r"^([A-Za-z0-9_.:-]+):\s+flags=[^<]*<([^>]*)>", line)
            if m:
                cur_if = m.group(1)
                flags = set(m.group(2).split(","))
                cur_up = ("UP" in flags) and ("MULTICAST" in flags)
                continue
            if cur_if and cur_up:
                im = re.search(r"^\s+inet\s+(\d+\.\d+\.\d+\.\d+)\b", line)
                if im:
                    ip_str = im.group(1)
                    if cur_if.startswith(("utun", "awdl", "llw", "bridge", "ap", "anpi", "gif", "stf", "vmnet")):
                        continue
                    prio = 0 if cur_if.startswith("en") else (2 if cur_if == "lo0" else 1)
                    candidates.append((prio, cur_if, ip_str))
    candidates.sort()
    assert candidates, "No UP IPv4 interface available for mDNS test"
    return candidates[0][1], candidates[0][2]


def run_mdns_regression_tests(binary: str, pin: str):
    # [17/21] 冷启缺少网卡时严禁伪报 Ready，且 3 秒单调时钟重试必须实际触发
    print("[17/21] 冷启无网卡拒绝伪报 Ready + 3s 单调时钟重试验证 ...")
    st1 = tempfile.mktemp(prefix="vwhk_mdns1_", suffix=".dat")
    p1 = subprocess.Popen(
        [binary, "--iface", "nonexistent_if0", "--ip", "10.174.189.1",
         "--bind", "127.0.0.1", "--port", "17103", "--mdns-port", "15353",
         "--state", st1, "--pin", pin, "--mock"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        time.sleep(4.3)
        p1.terminate()
        out1, _ = p1.communicate(timeout=3)
        assert "[MDNS] Ready" not in out1, f"BUG: false Ready on nonexistent iface!\n{out1}"
        assert "not UP/matched yet" in out1, f"Missing init fail log:\n{out1}"
        assert "Still waiting for nonexistent_if0" in out1, f"3s retry did not trigger:\n{out1}"
    finally:
        if p1.poll() is None:
            p1.kill()
        if os.path.exists(st1):
            os.remove(st1)

    # [18/21] --iface auto 严格排除非 CarPlay 网卡（eth0/lo 等不误绑）
    print("[18/21] --iface auto 白名单隔离（不误绑 eth0/外部网卡）...")
    st2 = tempfile.mktemp(prefix="vwhk_mdns2_", suffix=".dat")
    p2 = subprocess.Popen(
        [binary, "--iface", "auto",
         "--bind", "127.0.0.1", "--port", "17104", "--mdns-port", "15354",
         "--state", st2, "--pin", pin, "--mock"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        time.sleep(1.0)
        p2.terminate()
        out2, _ = p2.communicate(timeout=3)
        assert "[MDNS] Ready" not in out2, f"BUG: auto mode leaked onto non-CarPlay iface!\n{out2}"
        assert "Waiting for CarPlay interface" in out2, f"Missing auto wait log:\n{out2}"
    finally:
        if p2.poll() is None:
            p2.kill()
        if os.path.exists(st2):
            os.remove(st2)

    # [19/21] 真实网卡动态读 IP + 真实 UDP mDNS 查询/应答解包校验（含 sf=1 / c#=3 / 正确 A 记录）
    ifname, ip_str = pick_test_ipv4_iface()
    print(f"[19/21] 真实网卡 ({ifname}={ip_str}) mDNS 加组 + _hap._tcp.local 查询/应答实测 ...")
    st3 = tempfile.mktemp(prefix="vwhk_mdns3_", suffix=".dat")
    mdns_port = 15355
    p3 = subprocess.Popen(
        [binary, "--iface", ifname, "--ip", "auto",
         "--bind", "127.0.0.1", "--port", "17105", "--mdns-port", str(mdns_port),
         "--state", st3, "--pin", pin, "--mock"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        wait_tcp_ready(17105)
        time.sleep(0.15)
        q = build_dns_ptr_query("_hap._tcp.local", txid=0x5A5A, unicast_qu=True)
        usock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        usock.settimeout(0.8)
        rsp = None
        try:
            for _ in range(5):
                usock.sendto(q, (ip_str, mdns_port))
                try:
                    rsp, _ = usock.recvfrom(2048)
                    break
                except socket.timeout:
                    continue
        finally:
            usock.close()
        assert rsp is not None, f"mDNS unicast query to {ip_str}:{mdns_port} timed out after 5 attempts"

        txid, flags, qd, an, ns, ar = struct.unpack("!HHHHHH", rsp[:12])
        assert txid == 0x5A5A, f"Unexpected txid: {hex(txid)}"
        assert flags == 0x8400, f"Unexpected flags: {hex(flags)}"
        assert an == 5, f"Expected 5 answer records (PTR/SRV/TXT/A + touareg.local A), got {an}"
        for tok in (b"TouaregAC", b"_hap", b"touareg-hk", b"\x07touareg\x05local", b"sf=1", b"c#=8", b"ci=2", b"pv=1.1", b"md=TouaregAC"):
            assert tok in rsp, f"Missing {tok!r} in mDNS response"
        ip_raw = socket.inet_aton(ip_str)
        assert rsp.endswith(ip_raw), f"A record IP mismatch: expected tail {ip_raw.hex()}, got {rsp[-4:].hex()}"

        p3.terminate()
        out3, _ = p3.communicate(timeout=3)
        assert f"[MDNS] Ready (count=1 port={mdns_port}): [{ifname}={ip_str}" in out3, f"Unexpected Ready log:\n{out3}"
    finally:
        if p3.poll() is None:
            p3.kill()
        if os.path.exists(st3):
            os.remove(st3)


def run_low_trim_backend_tests(binary: str, pin: str):
    """[20/21] 低配车真实 HTTP /caps 过滤 + [21/21] 硬件能力变化自动递增 c# 并刷新配件列表。"""
    import threading
    from http.server import BaseHTTPRequestHandler, HTTPServer

    print("[20/21] 低配车真实 HTTP /caps 动态过滤（严禁暴露未配备的僵尸配件）...")
    caps_state = {
        "ready": True,
        "viewOptsReady": True,
        "extViewOptsReady": True,
        "hasRow2": False,
        "hasDrvSeatHeat": True,
        "hasPsgSeatHeat": True,
        "hasDrvSeatVent": False,
        "hasPsgSeatVent": False,
        "hasSteeringWheelHeat": False,
        "hasAirCare": False,
        "fanMaxSteps": 7,
        "hasAmbient": False,
        "hasDrvMassage": False,
        "hasPsgMassage": False,
        "hasDriveMode": True,
        "hasSportMode": True,
        "hasOffroadMode": False,
        "hasAirSuspension": False,
        "hasStartStop": True,
        "hasHud": False,
        "hasHudSnow": False,
        "hasDynaudio": False,
        "hasBoot": False,
        "hasCabinSensor": True,
        "hasOutsideSensor": True,
        "hasOilSensor": False,
        "hasFuelSensor": True,
        "hasParkedSensor": True,
        "hvacOn": True,
        "acOn": True,
        "drvTempC": 22.0,
        "psgTempC": 22.0,
        "fanLevel": 2,
        "cabinTempC": 22.5,
        "outsideTempC": 16.0,
        "oilTempC": -999,
        "fuelPct": 68,
        "parked": True,
    }
    ext_calls = []
    ac_calls = []

    class MockCarHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def do_GET(self):
            if self.path.startswith("/caps"):
                if caps_state.get("test_failure"):
                    self.send_error(503)
                    return
                body = json.dumps(caps_state).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path.startswith("/ac?k=ac&"):
                ac_calls.append(self.path)
                if "v=0" in self.path:
                    caps_state["acOn"] = False
                    body = "制冷已关闭".encode("utf-8")
                else:
                    caps_state["acOn"] = True
                    body = "制冷已打开".encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path.startswith("/ac?k=swh&"):
                ac_calls.append(self.path)
                val = 0
                if "v=" in self.path:
                    try:
                        val = int(self.path.split("v=")[1].split("&")[0])
                    except ValueError:
                        val = 0
                caps_state["swhLevel"] = val
                body = ("方向盘加热已关闭" if val <= 0 else f"方向盘加热已调到{val}档").encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path.startswith("/ac?k=drv_seat_heat"):
                # 模拟 /ac 后端失败（即便返回 200 纯文本“控制失败”，car_bridge_set 也必须判失败并回滚缓存）
                body = "主驾座椅加热控制失败".encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path.startswith("/ac?k=drv_temp_c"):
                body = "车机空调服务尚未就绪".encode("utf-8")
                self.send_response(503)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            else:
                body = b'{"ok":true}'
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        def do_POST(self):
            cl = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(cl).decode("utf-8", errors="ignore")
            ext_calls.append(raw)
            body = b'{"ok":false,"unsupported":true,"reply":"unequipped"}'
            self.send_response(400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    httpd = HTTPServer(("127.0.0.1", 0), MockCarHandler)
    backend_port = httpd.server_address[1]
    t = threading.Thread(target=httpd.serve_forever, daemon=True)
    t.start()

    hap_port = 17109
    state_file = tempfile.mktemp(prefix="vwhk_lowtrim_", suffix=".dat")
    proc = subprocess.Popen(
        [binary, "--iface", "none", "--bind", "127.0.0.1",
         "--port", str(hap_port), "--backend-port", str(backend_port),
         "--state", state_file, "--pin", pin],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        # 等待启动并同步完 /caps
        deadline = time.time() + 5.0
        while time.time() < deadline:
            try:
                s = socket.create_connection(("127.0.0.1", hap_port), timeout=0.3)
                s.close()
                break
            except OSError:
                time.sleep(0.1)

        ios_priv = Ed25519PrivateKey.generate()
        ios_id = "LOW-TRIM-TEST-IOS-01"
        acc_id, acc_pk = do_pair_setup(hap_port, pin, ios_id, ios_priv)

        c2 = do_pair_verify(hap_port, ios_id, ios_priv, acc_id, acc_pk)
        st, body = c2.request("GET", "/accessories")
        assert st == 200, f"GET /accessories failed: {st}"
        accs = json.loads(body.decode("utf-8"))["accessories"]
        aids = {a["aid"] for a in accs}
        # 必须隐藏全部未配备项（通风 7/8、净化 11、方向盘 13、后排 14、氛围灯 15、按摩 16/17、越野 19、空悬 20/29、HUD 22/23、机油传感器 26、未报出的驾驶模式 30~34）
        must_hide = {7, 8, 11, 13, 14, 15, 16, 17, 19, 20, 22, 23, 26, 29, 30, 31, 32, 33, 34}
        leaked = aids & must_hide
        assert not leaked, f"BUG: Low-trim car exposed unequipped AIDs: {sorted(leaked)}"
        # 已配备项必须保留（含基础标配 aid=35 独立空调制冷 A/C）
        must_have = {1, 2, 3, 4, 5, 6, 9, 10, 12, 18, 21, 24, 25, 27, 28, 35}
        assert must_have.issubset(aids), f"Missing equipped AIDs: {sorted(must_have - aids)}"

        # Issue #14: 真实 HTTP 后端验证独立关闭 A/C (aid=35 -> GET /ac?k=ac&v=0)，绝不触发 hvac_on=0
        st_ac_off, _ = c2.request(
            "PUT", "/characteristics",
            json.dumps({"characteristics": [{"aid": 35, "iid": 10, "value": False}]}).encode("utf-8"),
            "application/hap+json"
        )
        assert st_ac_off == 204 and ac_calls == ["/ac?k=ac&v=0"] and caps_state["acOn"] is False and caps_state["hvacOn"] is True, \
            f"Real backend AC off failed: st={st_ac_off} ac_calls={ac_calls} caps={caps_state}"
        st_ac_rd, ac_rd_body = c2.request("GET", "/characteristics?id=35.10,3.11")
        assert st_ac_rd == 200
        ac_rd_map = {(x["aid"], x["iid"]): x["value"] for x in json.loads(ac_rd_body.decode("utf-8"))["characteristics"]}
        assert ac_rd_map[(35, 10)] is False and ac_rd_map[(3, 11)] == 3, f"AC state mismatch after real backend off: {ac_rd_map}"

        # 尝试强写被屏蔽的 AID 16（主驾座椅按摩）必须返回合规 207 Multi-Status（带 aid/iid/-70404）且绝不转发给后端
        st_put, put_body = c2.request(
            "PUT", "/characteristics",
            json.dumps({"characteristics": [{"aid": 16, "iid": 10, "value": 1}]}).encode("utf-8"),
            "application/hap+json"
        )
        put_j = json.loads(put_body.decode("utf-8"))["characteristics"]
        assert st_put == 207 and not ext_calls and put_j[0] == {"aid": 16, "iid": 10, "status": -70404}, \
            f"Disabled AID 16 was not blocked with HAP 207 aid/iid/-70404: st={st_put} ext={ext_calls} body={put_body}"

        # P1-6: 写已启用配件 AID 21（自动启停），模拟后端返回 400 {"ok":false} -> 必须透传 207 Multi-Status (-70402)，绝不伪报 204！
        st_fail, fail_body = c2.request(
            "PUT", "/characteristics",
            json.dumps({"characteristics": [{"aid": 21, "iid": 10, "value": 0}]}).encode("utf-8"),
            "application/hap+json"
        )
        fail_j = json.loads(fail_body.decode("utf-8"))["characteristics"]
        assert st_fail == 207 and len(ext_calls) == 1 and fail_j[0] == {"aid": 21, "iid": 10, "status": -70402}, \
            f"Backend write failure must return 207 (-70402), not 204: st={st_fail} ext={ext_calls} body={fail_body}"

        # P1-1(R2): /ac 写失败（200 纯文本失败与 503 未就绪）必须返回 207 (-70402)、回滚本地缓存且绝不发虚假 EVENT！
        c_sub = do_pair_verify(hap_port, ios_id, ios_priv, acc_id, acc_pk)
        try:
            st_sub, _ = c_sub.request("PUT", "/characteristics", json.dumps({"characteristics": [
                {"aid": 2, "iid": 11, "ev": True},
                {"aid": 3, "iid": 13, "ev": True},
            ]}).encode("utf-8"), "application/hap+json")
            assert st_sub == 204
            st_ac1, ac1_body = c2.request(
                "PUT", "/characteristics",
                json.dumps({"characteristics": [{"aid": 2, "iid": 11, "value": 100}]}).encode("utf-8"),
                "application/hap+json"
            )
            assert st_ac1 == 207 and json.loads(ac1_body.decode("utf-8"))["characteristics"][0] == {"aid": 2, "iid": 11, "status": -70402}, \
                f"/ac text error must return 207 (-70402): st={st_ac1} body={ac1_body}"
            st_ac2, ac2_body = c2.request(
                "PUT", "/characteristics",
                json.dumps({"characteristics": [{"aid": 3, "iid": 13, "value": 25.0}]}).encode("utf-8"),
                "application/hap+json"
            )
            assert st_ac2 == 207 and json.loads(ac2_body.decode("utf-8"))["characteristics"][0] == {"aid": 3, "iid": 13, "status": -70402}, \
                f"/ac 503 must return 207 (-70402): st={st_ac2} body={ac2_body}"
            # 验证缓存已干净回滚（主驾座椅加热仍为 0，主驾温度仍为 22.0）
            st_chk, chk_body = c2.request("GET", "/characteristics?id=2.11,3.13")
            assert st_chk == 200
            chk_map = {(x["aid"], x["iid"]): x["value"] for x in json.loads(chk_body.decode("utf-8"))["characteristics"]}
            assert chk_map[(2, 11)] == 0 and abs(chk_map[(3, 13)] - 22.0) < 0.05, f"Cache not rolled back: {chk_map}"
            # 验证对非法只读 iid=9 写入返回 207 (-70404)
            st_bad_iid, bad_iid_body = c2.request(
                "PUT", "/characteristics",
                json.dumps({"characteristics": [{"aid": 2, "iid": 9, "value": 1}]}).encode("utf-8"),
                "application/hap+json"
            )
            assert st_bad_iid == 207 and json.loads(bad_iid_body.decode("utf-8"))["characteristics"][0] == {"aid": 2, "iid": 9, "status": -70404}, \
                f"Invalid iid=9 must return 207 (-70404): st={st_bad_iid} body={bad_iid_body}"
            # 验证订阅连接绝未收到任何虚假 EVENT 推送
            got_spurious = False
            try:
                c_sub.recv_event(timeout=0.5)
                got_spurious = True
            except socket.timeout:
                pass
            assert not got_spurious, "BUG: failed /ac writes emitted spurious EVENT!"
        finally:
            c_sub.close()

        # [21/21] 硬件能力动态变化（如后来检测到 HUD/氛围灯上线）应自动递增 c# 并刷新 /accessories
        print("[21/21] 硬件能力掩码变更自动递增 c# 并刷新配件目录 ...")
        with open(state_file, "rb") as sf:
            raw_before = sf.read()
        c_before = struct.unpack("<I", raw_before[8:12])[0]
        caps_state["hasHud"] = True
        caps_state["hasAmbient"] = True
        caps_state["hasSteeringWheelHeat"] = True

        # 后台巡检周期为 5s，轮询等待最多 8s 直到 state.dat 中 c# 自动递增
        c_after = c_before
        t_wait = time.time() + 8.0
        while time.time() < t_wait:
            time.sleep(0.3)
            with open(state_file, "rb") as sf:
                raw_after = sf.read()
            if len(raw_after) >= 12:
                c_after = struct.unpack("<I", raw_after[8:12])[0]
                if c_after == c_before + 1:
                    break
        assert c_after == c_before + 1, f"Expected c# bump {c_before}->{c_before+1}, got {c_after}"

        st2, body2 = c2.request("GET", "/accessories")
        assert st2 == 200
        aids2 = {a["aid"] for a in json.loads(body2.decode("utf-8"))["accessories"]}
        assert 13 in aids2 and 15 in aids2 and 22 in aids2 and 23 not in aids2, f"Dynamic cap refresh mismatch: {sorted(aids2)}"

        # Issue #14-5: 真实 HTTP 后端验证方向盘加热 (aid=13) 相对步进 3->2->1->2->3->0
        ac_calls.clear()
        st_swh, _ = c2.request(
            "PUT", "/characteristics",
            json.dumps({"characteristics": [{"aid": 13, "iid": 10, "value": True}]}).encode("utf-8"),
            "application/hap+json"
        )
        assert st_swh == 204
        for spd, exp_on, exp_pct in [(85, True, 66), (45, True, 33), (45, True, 66), (100, True, 100), (0, False, 0)]:
            st_swh, _ = c2.request(
                "PUT", "/characteristics",
                json.dumps({"characteristics": [{"aid": 13, "iid": 11, "value": spd}]}).encode("utf-8"),
                "application/hap+json"
            )
            assert st_swh == 204
            st_rd, rd_b = c2.request("GET", "/characteristics?id=13.10,13.11")
            assert st_rd == 200
            ch13 = {(x["aid"], x["iid"]): x["value"] for x in json.loads(rd_b.decode("utf-8"))["characteristics"]}
            assert ch13[(13, 10)] is exp_on and ch13[(13, 11)] == exp_pct, \
                f"Real backend SWH aid=13 spd={spd} expected ({exp_on},{exp_pct}), got {ch13}"
        assert ac_calls == [
            "/ac?k=swh&v=3", "/ac?k=swh&v=2", "/ac?k=swh&v=1",
            "/ac?k=swh&v=2", "/ac?k=swh&v=3", "/ac?k=swh&v=0",
        ], f"Unexpected real backend SWH calls: {ac_calls}"

        # [22/22] 遥测传感器锁存与瞬态防抖：模拟 dash.state 清空/切原车地图与冷热车机油温归零 -> c# 绝不抖动、配件一个不丢
        print("[22/22] 遥测传感器锁存与瞬态防抖（dash.state 缺失/冷热车油温翻转 c# 必须纹丝不动）...")
        caps_state["hasOilSensor"] = True
        caps_state["oilTempC"] = 62
        t_wait2 = time.time() + 8.0
        c_oil = c_after
        while time.time() < t_wait2:
            time.sleep(0.3)
            with open(state_file, "rb") as sf:
                raw_oil = sf.read()
            if len(raw_oil) >= 12:
                c_oil = struct.unpack("<I", raw_oil[8:12])[0]
                if c_oil == c_after + 1:
                    break
        assert c_oil == c_after + 1, f"Expected oil sensor add c# {c_after}->{c_after+1}, got {c_oil}"

        # 瞬间模拟全部 5 个遥测传感器丢失（dash.state 消失/冷车）+ 瞬态 1 次 HUD 假丢失
        caps_state["hasCabinSensor"] = False
        caps_state["hasOutsideSensor"] = False
        caps_state["hasOilSensor"] = False
        caps_state["oilTempC"] = -999
        caps_state["hasFuelSensor"] = False
        caps_state["hasParkedSensor"] = False
        caps_state["hasHud"] = False
        time.sleep(6.2)
        with open(state_file, "rb") as sf:
            raw_stable = sf.read()
        c_stable = struct.unpack("<I", raw_stable[8:12])[0]
        assert c_stable == c_oil, f"BUG: transient/sensor drop bumped c# {c_oil} -> {c_stable}!"
        st3, body3 = c2.request("GET", "/accessories")
        assert st3 == 200
        aids3 = {a["aid"] for a in json.loads(body3.decode("utf-8"))["accessories"]}
        for must_keep in (22, 24, 25, 26, 27, 28):
            assert must_keep in aids3, f"BUG: latched/debounced AID {must_keep} dropped: {sorted(aids3)}"
        # 目录保留不等于可以读取旧值。断连、缺值和数值恢复分别核验。
        for accessory in json.loads(body3)["accessories"]:
            if 24 <= accessory["aid"] <= 28:
                vals = [ch["value"] for svc in accessory["services"] for ch in svc["characteristics"] if ch["iid"] == 10]
                assert vals == [None], accessory
        st, body = c2.request("GET", "/characteristics?id=24.10,25.10,26.10,27.10,28.10")
        assert st == 207 and [ch["status"] for ch in json.loads(body)["characteristics"]] == [-70402] * 5
        caps_state["hasCabinSensor"] = True
        caps_state["hasHud"] = True
        for failed, temp, expected in [(False, None, 207), (False, 22.5, 200), (True, 22.5, 207), (False, 23.0, 200)]:
            caps_state.update(test_failure=failed, cabinTempC=temp)
            st, body = c2.request("GET", "/characteristics?id=24.10")
            assert st == expected, body
            if expected == 200:
                assert json.loads(body)["characteristics"][0]["value"] == temp
        c2.close()
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()
        httpd.shutdown()
        if os.path.exists(state_file):
            os.remove(state_file)


def run_pair_lockout_tests(binary: str, pin: str):
    """[23/23] /pair-setup 连续错误冷却保护（不改固定配对码）：正常输错无感恢复 + 连错 5 次触发 BUSY 冷却 + 冷却后恢复成功。"""
    print("[23/23] /pair-setup 连续错误冷却保护（5 次触发 BUSY 冷却 & 冷却后/成功后自动恢复）...")
    hap_port = 17111
    state_file = tempfile.mktemp(prefix="vwhk_lockout_", suffix=".dat")
    proc = subprocess.Popen(
        [binary, "--iface", "none", "--bind", "127.0.0.1",
         "--port", str(hap_port), "--state", state_file,
         "--pin", pin, "--pair-lockout-sec", "2", "--mock"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        deadline = time.time() + 5.0
        while time.time() < deadline:
            try:
                s = socket.create_connection(("127.0.0.1", hap_port), timeout=0.3)
                s.close()
                break
            except OSError:
                time.sleep(0.1)

        ios_sk = Ed25519PrivateKey.generate()
        ios_id = "LOCKOUT-TEST-IOS-01"

        # 23a) 正常车主偶发输错 2 次后立刻输对：无感成功并清零失败计数
        for _ in range(2):
            do_pair_setup(hap_port, "111-11-111", ios_id, ios_sk, expect_fail=True)
        acc_id, acc_pk = do_pair_setup(hap_port, pin, ios_id, ios_sk)
        cli = do_pair_verify(hap_port, ios_id, ios_sk, acc_id, acc_pk)
        st, rb = cli.request("POST", "/pairings", tlv_encode([
            (TLV_STATE, 1), (TLV_METHOD, 4), (TLV_IDENTIFIER, ios_id.encode())
        ]), "application/pairing+tlv8")
        assert st == 200 and TLV_ERROR not in tlv_decode(rb)
        cli.close()

        # 23b) 连续输错 5 次：前 5 次均正常返回 HAP_ERR_AUTHENTICATION (0x02)，第 6 次立即被冷却拦截返回 HAP_ERR_BUSY (0x07)
        for attempt in range(5):
            do_pair_setup(hap_port, f"900-00-00{attempt}", ios_id, ios_sk, expect_fail=True)

        cli_busy = HapClient("127.0.0.1", hap_port)
        try:
            st, rb = cli_busy.request("POST", "/pair-setup",
                                      tlv_encode([(TLV_STATE, 1), (TLV_METHOD, 0)]),
                                      "application/pairing+tlv8")
            assert st == 200, f"Expected HTTP 200 TLV during cooldown, got {st}"
            m2 = tlv_decode(rb)
            assert m2.get(TLV_STATE) == b"\x02", f"Unexpected state during cooldown: {m2}"
            assert m2.get(TLV_ERROR) == b"\x07", f"Expected HAP_ERR_BUSY (0x07) during cooldown, got {m2}"
            assert TLV_PUBLIC_KEY not in m2, f"Must not leak SRP pubkey during cooldown: {m2}"
        finally:
            cli_busy.close()

        # 23c) 等待 2.2 秒冷却窗口结束后：使用正确固定配对码一次完成配对并正常 Pair-Verify
        time.sleep(2.2)
        acc_id2, acc_pk2 = do_pair_setup(hap_port, pin, ios_id, ios_sk)
        cli_ok = do_pair_verify(hap_port, ios_id, ios_sk, acc_id2, acc_pk2)
        try:
            st, _ = cli_ok.request("GET", "/accessories")
            assert st == 200, f"GET /accessories after cooldown recovery failed: {st}"
        finally:
            cli_ok.close()
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()
        if os.path.exists(state_file):
            os.remove(state_file)


def run_hardening_regression_tests(binary: str, pin: str):
    """[24-26/26] v25.5 安全与协议加固回归：Content-Length 回绕拒收 / r:false+ev:true 回 204 / 慢客户端写超时不冻主循环。"""
    print("[24/26] Content-Length 4294967295 / 负数 / 非数字 严格拒收且进程存活 ...")
    hap_port = 17113
    state_file = tempfile.mktemp(prefix="vwhk_harden_", suffix=".dat")
    proc = subprocess.Popen(
        [binary, "--iface", "none", "--bind", "127.0.0.1",
         "--port", str(hap_port), "--state", state_file,
         "--pin", pin, "--mock"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    try:
        wait_tcp_ready(hap_port)
        ios_sk = Ed25519PrivateKey.generate()
        ios_id = "HARDEN-TEST-IOS-01"
        acc_id, acc_pk = do_pair_setup(hap_port, pin, ios_id, ios_sk)

        # 24a) 明文畸形 Content-Length（4294967295、-1、abc、999999999999、32768）全部安全拒收不崩溃
        for bad_cl in ("4294967295", "-1", "abc", "999999999999", "32768", "10abc"):
            s = socket.create_connection(("127.0.0.1", hap_port), timeout=2.0)
            s.settimeout(2.0)
            try:
                raw_req = (
                    f"PUT /characteristics HTTP/1.1\r\n"
                    f"Host: touareg-hk.local\r\n"
                    f"Content-Length: {bad_cl}\r\n\r\n"
                    f"{{}}"
                ).encode("ascii")
                s.sendall(raw_req)
                resp = b""
                try:
                    while True:
                        ch = s.recv(1024)
                        if not ch:
                            break
                        resp += ch
                except (ConnectionResetError, socket.timeout):
                    pass
                assert b"400 Bad Request" in resp or resp == b"", f"bad_cl={bad_cl} unexpected resp={resp!r}"
            finally:
                s.close()

        # 24b) 加密会话内发 Content-Length: 4294967295 同样拒收断开且绝不 malloc(0) 崩溃
        cli_bad = do_pair_verify(hap_port, ios_id, ios_sk, acc_id, acc_pk)
        try:
            bad_enc = (
                "PUT /characteristics HTTP/1.1\r\n"
                "Host: touareg-hk.local\r\n"
                "Content-Type: application/hap+json\r\n"
                "Content-Length: 4294967295\r\n\r\n"
                "{\"characteristics\":[]}"
            ).encode("ascii")
            cli_bad._send_raw(bad_enc)
            cli_bad.sock.settimeout(2.0)
            got_400_or_eof = False
            try:
                cli_bad._recv_more()
                if b"400 Bad Request" in cli_bad.dec_buf:
                    got_400_or_eof = True
            except (ConnectionError, OSError):
                got_400_or_eof = True
            assert got_400_or_eof, f"Encrypted CL=4294967295 was not rejected: {cli_bad.dec_buf!r}"
        finally:
            cli_bad.close()

        # 确认守护进程完全健康可继续建立正常加密会话
        cli = do_pair_verify(hap_port, ios_id, ios_sk, acc_id, acc_pk)
        try:
            print('[25/26] JSON "r":false,"ev":true 精准回 204 No Content（不再被跨字段 true 误判）...')
            st_r_false, rb_r_false = cli.request(
                "PUT", "/characteristics",
                b'{"characteristics":[{"aid":3,"iid":11,"value":3,"r":false,"ev":true}]}'
            )
            assert st_r_false == 204 and rb_r_false == b"", \
                f'Expected 204 for {{"r":false,"ev":true}}, got st={st_r_false} body={rb_r_false!r}'

            st_r_true, rb_r_true = cli.request(
                "PUT", "/characteristics",
                b'{"characteristics":[{"aid":3,"iid":11,"value":3,"r":true,"ev":false}]}'
            )
            assert st_r_true == 200 and b'"value":3' in rb_r_true, \
                f'Expected 200 with value for {{"r":true,"ev":false}}, got st={st_r_true} body={rb_r_true!r}'

            st_r_one, rb_r_one = cli.request(
                "PUT", "/characteristics",
                b'{"characteristics":[{"aid":3,"iid":11,"value":3,"r": 1}]}'
            )
            assert st_r_one == 200 and b'"value":3' in rb_r_one, \
                f'Expected 200 with value for {{"r": 1}}, got st={st_r_one} body={rb_r_one!r}'

            print("[26/26] 慢客户端写超时自动断链且不冻结事件循环 ...")
            cli_slow = do_pair_verify(hap_port, ios_id, ios_sk, acc_id, acc_pk)
            try:
                # 缩小客户端接收缓冲并持续发 GET /accessories 不读取响应，直至触发服务端 send_all 写超时
                cli_slow.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
                req_bytes = b"GET /accessories HTTP/1.1\r\nHost: touareg-hk.local\r\n\r\n"
                for _ in range(40):
                    try:
                        cli_slow._send_raw(req_bytes)
                    except OSError:
                        break
                # 另开健康客户端（或用 cli）在 3.5s 内必须能收到 200 OK，证明事件循环未被慢客户端永久冻结
                t0 = time.monotonic()
                st_ok, _ = cli.request("GET", "/characteristics?id=3.11")
                dt = time.monotonic() - t0
                assert st_ok == 200 and dt < 3.5, f"Healthy client blocked by slow client: st={st_ok} dt={dt:.2f}s"
            finally:
                cli_slow.close()
        finally:
            cli.close()
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()
        if os.path.exists(state_file):
            os.remove(state_file)


def run_pairing_removal_tests(binary: str) -> None:
    """移除最后一个管理员后必须能重新配对；旧版本留下的「只剩成员」状态启动时自愈。"""
    print("[27/28] 移除最后一个管理员：清空成员、断开旧会话、可重新配对 ...")
    raw = lambda k: k.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)

    def rm(cli, who):
        return tlv_decode(cli.request("POST", "/pairings", tlv_encode(
            [(TLV_STATE, 1), (0, 4), (1, who)]), "application/pairing+tlv8")[1])

    def add(cli, who, key, perm):
        d = tlv_decode(cli.request("POST", "/pairings", tlv_encode(
            [(TLV_STATE, 1), (0, 3), (1, who), (3, raw(key)), (0x0B, perm)]), "application/pairing+tlv8")[1])
        assert 7 not in d, d

    def is_dead(cli):
        try:
            return cli.request("GET", "/characteristics?id=2.10")[0] != 200
        except (ConnectionError, OSError):
            return True

    fd, state = tempfile.mkstemp(prefix="hap_rm_")
    os.close(fd)
    os.remove(state)
    port = 17115
    args = [binary, "--iface", "none", "--bind", "127.0.0.1", "--port", str(port), "--state", state, "--mock"]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    try:
        wait_tcp_ready(port)
        own, own2, fam = (Ed25519PrivateKey.generate() for _ in range(3))
        acc = do_pair_setup(port, "202-61-129", "OWNER", own)
        c1 = do_pair_verify(port, "OWNER", own, *acc)
        add(c1, b"OWNER2", own2, b"\x01")
        add(c1, b"FAMILY", fam, b"\x00")
        c2 = do_pair_verify(port, "OWNER2", own2, *acc)
        m = do_pair_verify(port, "FAMILY", fam, *acc)
        # 还有另一个管理员时，只断开被移除的人，成员照常可用
        assert 7 not in rm(c2, b"OWNER")
        assert is_dead(c1), "removed admin session must be closed"
        assert m.request("GET", "/characteristics?id=2.10")[0] == 200
        assert 7 not in rm(c2, b"OWNER2")
        assert is_dead(c2) and is_dead(m), "all sessions must close after last admin removed"
        new = Ed25519PrivateKey.generate()
        acc2 = do_pair_setup(port, "202-61-129", "NEWOWNER", new)
        c3 = do_pair_verify(port, "NEWOWNER", new, *acc2)
        add(c3, b"FAMILY", fam, b"\x00")
        assert c3.request("GET", "/characteristics?id=2.10")[0] == 200
        c3.close()

        print("[28/28] 旧版遗留「只剩成员」的 state.dat 启动即自愈 ...")
        proc.terminate()
        proc.wait(timeout=3)
        blob = open(state, "rb").read()
        at = blob.index(b"NEWOWNER") + 64 + 32          # pairing_entry_t: id[64] ltpk[32] perm
        assert blob[at] == 1, "pairing_entry_t layout changed"
        with open(state, "wb") as f:
            f.write(blob[:at] + b"\x00" + blob[at + 1:])
        proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        wait_tcp_ready(port)
        do_pair_verify(port, "AGAIN", new, *do_pair_setup(port, "202-61-129", "AGAIN", new)).close()
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=3)
        if os.path.exists(state):
            os.remove(state)


def run_admin_demotion_and_bcm1_tests(binary: str) -> None:
    """[29/30] 管理员降权死锁修复 + perm 位宽一致(perm & 0x01) + mDNS sf=1；[30/30] hap_mdns_peer_allowed_v6 拒绝 bcm1 IPv4-mapped。"""
    print("[29/30] ADD_PAIRING 降权最后管理员清空配对/刷新会话/重置 mDNS sf=1 + perm&0x01 一致性 ...")
    raw = lambda k: k.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)

    def add_or_update(cli, who, key, perm):
        return tlv_decode(cli.request("POST", "/pairings", tlv_encode(
            [(TLV_STATE, 1), (0, 3), (1, who), (3, raw(key)), (0x0B, perm)]), "application/pairing+tlv8")[1])

    def list_pairings(cli):
        return tlv_decode(cli.request("POST", "/pairings", tlv_encode(
            [(TLV_STATE, 1), (0, 5)]), "application/pairing+tlv8")[1])

    def rm_pairing(cli, who):
        return tlv_decode(cli.request("POST", "/pairings", tlv_encode(
            [(TLV_STATE, 1), (0, 4), (1, who)]), "application/pairing+tlv8")[1])

    def is_dead(cli):
        try:
            return cli.request("GET", "/characteristics?id=2.10")[0] != 200
        except (ConnectionError, OSError):
            return True

    fd, state = tempfile.mkstemp(prefix="hap_demote_")
    os.close(fd)
    os.remove(state)
    port = 17117
    args = [binary, "--iface", "none", "--bind", "127.0.0.1", "--port", str(port), "--state", state, "--mock"]
    proc = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        wait_tcp_ready(port)
        own, own2, fam, ext_admin = (Ed25519PrivateKey.generate() for _ in range(4))
        acc = do_pair_setup(port, "202-61-129", "OWNER", own)
        c1 = do_pair_verify(port, "OWNER", own, *acc)
        assert TLV_ERROR not in add_or_update(c1, b"OWNER2", own2, b"\x01")
        assert TLV_ERROR not in add_or_update(c1, b"FAMILY", fam, b"\x00")
        c2 = do_pair_verify(port, "OWNER2", own2, *acc)
        m = do_pair_verify(port, "FAMILY", fam, *acc)

        # 29a) 降权非最后一个管理员：OWNER2 现有加密会话保留读权限，但立即丧失 /pairings 管理权（刷新 c->is_admin）
        assert TLV_ERROR not in add_or_update(c1, b"OWNER2", own2, b"\x00")
        assert c2.request("GET", "/characteristics?id=2.10")[0] == 200
        assert list_pairings(c2).get(TLV_ERROR) == b"\x02", "Demoted admin session must immediately lose /pairings access"
        assert m.request("GET", "/characteristics?id=2.10")[0] == 200

        # 29b) 降权最后一个管理员：清空全部成员、落盘 0 配对、断开全部旧会话、重置 mDNS sf=1、无需重启即可重新配对
        assert TLV_ERROR not in add_or_update(c1, b"OWNER", own, b"\x00")
        assert is_dead(c1) and is_dead(c2) and is_dead(m), "All sessions must close after last admin demoted"
        with open(state, "rb") as sf:
            raw_sf = sf.read()
        _, _, _, npair = struct.unpack_from("<IIII", raw_sf, 0)
        assert npair == 0, f"Expected num_pairings=0 after last admin demotion, got {npair}"

        # 立即重新配对 + 29c) perm=0x03 (perm & 0x01) 在 Pair-Verify 与 pairings_clear_if_no_admin 中一致视作管理员
        new_own = Ed25519PrivateKey.generate()
        acc2 = do_pair_setup(port, "202-61-129", "OWNER3", new_own)
        c3 = do_pair_verify(port, "OWNER3", new_own, *acc2)
        assert TLV_ERROR not in add_or_update(c3, b"ADMIN_EXT", ext_admin, b"\x03")
        c_ext = do_pair_verify(port, "ADMIN_EXT", ext_admin, *acc2)
        assert TLV_ERROR not in list_pairings(c_ext), "perm=0x03 must have admin privileges via (perm & 0x01)"
        assert TLV_ERROR not in rm_pairing(c_ext, b"OWNER3")
        assert is_dead(c3)
        assert TLV_ERROR not in list_pairings(c_ext), "perm=0x03 sole admin must remain paired and active"
        c_ext.close()

        proc.terminate()
        out, _ = proc.communicate(timeout=3)
        assert "Last admin demoted" in out, f"Missing last-admin-demoted log:\n{out}"
        assert "[MDNS] State updated: sf=1" in out, f"Missing mDNS sf=1 reset log:\n{out}"
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()
        if os.path.exists(state):
            os.remove(state)

    print("[30/30] hap_mdns_peer_allowed_v6 拒绝 bcm1 (::ffff:10.173.189.*) 并放行 bcm0 / wired / loopback ...")
    hk_dir = os.path.dirname(os.path.abspath(__file__))
    hap_mdns_c = os.path.join(hk_dir, "hap_mdns.c")
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    assert os.path.exists(hap_mdns_c), f"hap_mdns.c not found at {hap_mdns_c}"
    if cc:
        harness = r'''
#include "hap_mdns.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

void crypto_sha512(uint8_t hash[64], const uint8_t *message, size_t message_size) {
    (void)message; (void)message_size;
    memset(hash, 0, 64);
}

static int check_v6(const char *addr_str, int expect) {
    struct sockaddr_in6 sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin6_family = AF_INET6;
    if (inet_pton(AF_INET6, addr_str, &sa.sin6_addr) != 1) {
        fprintf(stderr, "inet_pton failed: %s\n", addr_str);
        return 1;
    }
    hap_mdns_t m;
    memset(&m, 0, sizeof(m));
    int got = hap_mdns_peer_allowed_v6(&m, &sa);
    if (got != expect) {
        fprintf(stderr, "MISMATCH %s: got=%d expect=%d\n", addr_str, got, expect);
        return 1;
    }
    return 0;
}

int main(void) {
    int err = 0;
    err |= check_v6("::1", 1);
    err |= check_v6("::ffff:127.0.0.1", 1);
    err |= check_v6("::ffff:10.174.189.2", 1);
    err |= check_v6("::ffff:10.173.189.9", 0);
    err |= check_v6("::ffff:169.254.10.20", 1);
    err |= check_v6("::ffff:192.168.1.50", 0);
    return err;
}
'''
        with tempfile.TemporaryDirectory(prefix="hap_v6_test_") as td:
            src_p = os.path.join(td, "test_v6_acl.c")
            bin_p = os.path.join(td, "test_v6_acl")
            with open(src_p, "w", encoding="utf-8") as f:
                f.write(harness)
            subprocess.check_call([cc, "-O1", "-Wall", "-Wextra", "-Wno-unused-parameter",
                                   "-I", hk_dir, src_p, hap_mdns_c, "-o", bin_p])
            subprocess.check_call([bin_p])
    else:
        src_txt = open(hap_mdns_c, encoding="utf-8").read()
        assert "b1 == 173" not in src_txt, "hap_mdns.c still allows b1 == 173 (bcm1)!"

    # Test SIGTERM + state.dat removal (8080 reset_homekit lifecycle):
    # After SIGTERM, vw_homekit must exit cleanly without recreating a deleted state.dat,
    # and the next launch initializes a fresh unpaired identity.
    with tempfile.TemporaryDirectory(prefix="hap_reset_test_") as td:
        def _pick_free_port():
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.bind(("127.0.0.1", 0))
            p = s.getsockname()[1]
            s.close()
            return p

        st_path = os.path.join(td, "state.dat")
        log_path = os.path.join(td, "hk.log")
        port = _pick_free_port()
        p1 = subprocess.Popen(
            [binary, "--mock", "--iface", "none", "--bind", "127.0.0.1",
             "--port", str(port), "--state", st_path, "--log", log_path],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        try:
            wait_tcp_ready(port)
            assert os.path.exists(st_path), "initial state.dat not created"
            old_bytes = open(st_path, "rb").read()
            p1.terminate()
            rc = p1.wait(timeout=5)
            assert rc == 0, f"expected clean SIGTERM exit 0, got {rc}"
        finally:
            if p1.poll() is None:
                p1.kill()
                p1.wait(timeout=3)

        os.unlink(st_path)
        assert not os.path.exists(st_path)

        port2 = _pick_free_port()
        p2 = subprocess.Popen(
            [binary, "--mock", "--iface", "none", "--bind", "127.0.0.1",
             "--port", str(port2), "--state", st_path, "--log", log_path],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        try:
            wait_tcp_ready(port2)
            assert os.path.exists(st_path), "restarted vw_homekit did not recreate state.dat"
            new_bytes = open(st_path, "rb").read()
            assert new_bytes != old_bytes, "reset identity should generate a new Ed25519 keypair"
            log_txt = open(log_path, encoding="utf-8", errors="replace").read()
            assert log_txt.count("Initialized new accessory identity") >= 2, log_txt
            p2.terminate()
            assert p2.wait(timeout=5) == 0
        finally:
            if p2.poll() is None:
                p2.kill()
                p2.wait(timeout=3)
    print("[PASS] SIGTERM clean shutdown (!g_stop guard) & state.dat reset generates fresh identity")


if __name__ == "__main__":
    main()
