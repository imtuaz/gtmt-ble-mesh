// gtmt_crypto.dart - AES-128-CCM va khung bao mat GTMT (ban Dart).
//
// Viet lai 1-1 tu firmware/common/gtmt_crypto.c (da test voi vector FIPS-197 va
// voi goi that cua board) -> app giai ma dung goi quang ba v2 (lop bao mat L1).
//
// Khung: [hdr:1][src:2][ctr:4][ciphertext:n][MIC:4]
//   hdr = (version << 4) | type, src/ctr big-endian
//   AAD   = 7 byte dau (khong ma hoa, nhung sua la sai MIC)
//   Nonce = hdr | src | ctr | "GTMT" | 00 00   (13 byte)
import 'dart:typed_data';

const int kFrameVersion = 1;
const int kFrameHdrLen = 7;
const int kTagLen = 4;
const int kFrameOverhead = kFrameHdrLen + kTagLen;
const int kFtAdvSample = 1;

/* ------------------------------ AES-128 ------------------------------ */

const List<int> _sbox = [
  0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
  0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
  0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
  0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
  0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
  0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
  0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
  0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
  0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
  0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
  0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
  0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
  0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
  0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
  0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
  0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
];

int _xtime(int x) => ((x << 1) ^ ((x & 0x80) != 0 ? 0x1b : 0)) & 0xff;

class Aes128 {
  final Uint8List _rk = Uint8List(176);

  Aes128(List<int> key) {
    assert(key.length == 16);
    _rk.setRange(0, 16, key);
    int rcon = 1;
    for (int i = 16; i < 176; i += 4) {
      int t0 = _rk[i - 4], t1 = _rk[i - 3], t2 = _rk[i - 2], t3 = _rk[i - 1];
      if (i % 16 == 0) {
        final tmp = t0;
        t0 = _sbox[t1] ^ rcon;
        t1 = _sbox[t2];
        t2 = _sbox[t3];
        t3 = _sbox[tmp];
        rcon = _xtime(rcon);
      }
      _rk[i] = _rk[i - 16] ^ t0;
      _rk[i + 1] = _rk[i - 15] ^ t1;
      _rk[i + 2] = _rk[i - 14] ^ t2;
      _rk[i + 3] = _rk[i - 13] ^ t3;
    }
  }

  Uint8List encryptBlock(List<int> input) {
    final s = Uint8List.fromList(input);
    for (int i = 0; i < 16; i++) {
      s[i] ^= _rk[i];
    }
    for (int round = 1; round <= 10; round++) {
      for (int i = 0; i < 16; i++) {
        s[i] = _sbox[s[i]];
      }
      // ShiftRows (cot chinh: s[r + 4c])
      int t = s[1];
      s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
      t = s[2]; s[2] = s[10]; s[10] = t;
      t = s[6]; s[6] = s[14]; s[14] = t;
      t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
      if (round != 10) {
        for (int c = 0; c < 16; c += 4) {
          final a0 = s[c], a1 = s[c + 1], a2 = s[c + 2], a3 = s[c + 3];
          final all = a0 ^ a1 ^ a2 ^ a3;
          s[c] = a0 ^ all ^ _xtime(a0 ^ a1);
          s[c + 1] = a1 ^ all ^ _xtime(a1 ^ a2);
          s[c + 2] = a2 ^ all ^ _xtime(a2 ^ a3);
          s[c + 3] = a3 ^ all ^ _xtime(a3 ^ a0);
        }
      }
      final o = round * 16;
      for (int i = 0; i < 16; i++) {
        s[i] ^= _rk[o + i];
      }
    }
    return s;
  }
}

/* ------------------------------ AES-CCM ------------------------------ */

const int _ccmL = 2;

Uint8List _ccmMac(Aes128 aes, List<int> nonce, List<int> aad, List<int> pt, int tagLen) {
  final b = Uint8List(16);
  b[0] = (aad.isNotEmpty ? 0x40 : 0) | (((tagLen - 2) ~/ 2) << 3) | (_ccmL - 1);
  b.setRange(1, 14, nonce);
  b[14] = (pt.length >> 8) & 0xff;
  b[15] = pt.length & 0xff;
  var x = aes.encryptBlock(b);

  if (aad.isNotEmpty) {
    final blk = Uint8List(16);
    blk[0] = (aad.length >> 8) & 0xff;
    blk[1] = aad.length & 0xff;
    final first = aad.length < 14 ? aad.length : 14;
    blk.setRange(2, 2 + first, aad);
    for (int i = 0; i < 16; i++) {
      x[i] ^= blk[i];
    }
    x = aes.encryptBlock(x);
    int pos = first;
    while (pos < aad.length) {
      final n = aad.length - pos < 16 ? aad.length - pos : 16;
      for (int i = 0; i < n; i++) {
        x[i] ^= aad[pos + i];
      }
      x = aes.encryptBlock(x);
      pos += n;
    }
  }
  for (int pos = 0; pos < pt.length; pos += 16) {
    final n = pt.length - pos < 16 ? pt.length - pos : 16;
    for (int i = 0; i < n; i++) {
      x[i] ^= pt[pos + i];
    }
    x = aes.encryptBlock(x);
  }
  return x;
}

Uint8List _ctrBlock(Aes128 aes, List<int> nonce, int i) {
  final a = Uint8List(16);
  a[0] = _ccmL - 1;
  a.setRange(1, 14, nonce);
  a[14] = (i >> 8) & 0xff;
  a[15] = i & 0xff;
  return aes.encryptBlock(a);
}

Uint8List _ctrXor(Aes128 aes, List<int> nonce, List<int> input) {
  final out = Uint8List(input.length);
  for (int pos = 0, blk = 1; pos < input.length; pos += 16, blk++) {
    final s = _ctrBlock(aes, nonce, blk);
    final n = input.length - pos < 16 ? input.length - pos : 16;
    for (int i = 0; i < n; i++) {
      out[pos + i] = input[pos + i] ^ s[i];
    }
  }
  return out;
}

/// Tra ve ban ro, hoac null neu sai MIC (sai khoa / du lieu bi sua)
Uint8List? ccmDecrypt(List<int> key, List<int> nonce, List<int> aad, List<int> ct, List<int> tag) {
  final aes = Aes128(key);
  final pt = _ctrXor(aes, nonce, ct);
  final mac = _ccmMac(aes, nonce, aad, pt, tag.length);
  final s0 = _ctrBlock(aes, nonce, 0);
  int diff = 0;
  for (int i = 0; i < tag.length; i++) {
    diff |= tag[i] ^ mac[i] ^ s0[i];
  }
  return diff == 0 ? pt : null;
}

/// Ma hoa (chi dung de test / tao goi mau)
Uint8List ccmEncrypt(List<int> key, List<int> nonce, List<int> aad, List<int> pt, int tagLen) {
  final aes = Aes128(key);
  final mac = _ccmMac(aes, nonce, aad, pt, tagLen);
  final ct = _ctrXor(aes, nonce, pt);
  final s0 = _ctrBlock(aes, nonce, 0);
  return Uint8List.fromList([...ct, for (int i = 0; i < tagLen; i++) mac[i] ^ s0[i]]);
}

/* ---------------------------- Khung GTMT ---------------------------- */

enum FrameError { length, version, mic }

class FrameResult {
  final int type;
  final int src;
  final int ctr;
  final Uint8List? plain;      // null neu loi
  final FrameError? error;
  const FrameResult(this.type, this.src, this.ctr, this.plain, this.error);
  bool get ok => error == null;
}

Uint8List _nonce(List<int> f) =>
    Uint8List.fromList([...f.sublist(0, kFrameHdrLen), 0x47, 0x54, 0x4D, 0x54, 0, 0]); // "GTMT"

/// Giai ma + kiem tra 1 khung. src/ctr van doc duoc ke ca khi sai MIC (chung la AAD, ban ro).
FrameResult frameOpen(List<int> key, List<int> f) {
  if (f.length < kFrameOverhead) return const FrameResult(0, 0, 0, null, FrameError.length);
  final type = f[0] & 0x0F;
  final src = (f[1] << 8) | f[2];
  final ctr = (f[3] << 24) | (f[4] << 16) | (f[5] << 8) | f[6];
  if ((f[0] >> 4) != kFrameVersion) return FrameResult(type, src, ctr, null, FrameError.version);
  final n = f.length - kFrameOverhead;
  final pt = ccmDecrypt(key, _nonce(f), f.sublist(0, kFrameHdrLen),
      f.sublist(kFrameHdrLen, kFrameHdrLen + n), f.sublist(kFrameHdrLen + n));
  return FrameResult(type, src, ctr, pt, pt == null ? FrameError.mic : null);
}

/// Dong goi + ma hoa (test)
Uint8List frameSeal(List<int> key, int type, int src, int ctr, List<int> pt) {
  final hdr = [
    (kFrameVersion << 4) | type, (src >> 8) & 0xff, src & 0xff,
    (ctr >> 24) & 0xff, (ctr >> 16) & 0xff, (ctr >> 8) & 0xff, ctr & 0xff,
  ];
  return Uint8List.fromList([...hdr, ...ccmEncrypt(key, _nonce(hdr), hdr, pt, kTagLen)]);
}
