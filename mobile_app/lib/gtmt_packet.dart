// gtmt_packet.dart - Giai ma Manufacturer Specific Data cua thiet bi GTMT.
//
// company ID 0xFFFF (flutter_blue_plus da tach ra lam key cua map), byte [0] = version.
//
// v1 (Cau 1, BAN RO, 11 byte):
//   [0] 1 | [1] seq | [2..3] T1 | [4..5] H1 | [6..7] T2 | [8..9] H2 | [10] status
//
// v2 (Cau 3, MA HOA AES-128-CCM - lop L1, 21 byte):
//   [0] 2 | khung L1 = hdr(1) src(2) ctr(4) | ciphertext(9) | MIC(4)
//   ban ro 9 byte = T1 H1 T2 H2 (LE, x100) + status
//   ctr = (boot << 20) | so lan do  -> dung lam seq va de chong phat lai
//
// T1/H1 = HTU21 (I2C), T2/H2 = DHT22. status bit0 = HTU21 OK, bit1 = DHT22 OK.
// 0x7FFF / 0xFFFF = khong hop le
import 'dart:typed_data';

import 'gtmt_crypto.dart';
import 'gtmt_keys.dart';

const int kCompanyId = 0xFFFF;
const int kVerPlain = 1;
const int kVerSecure = 2;
const int kPacketLen = 11;
const int kSecureLen = 1 + kFrameOverhead + 9;

/// Trang thai bao mat cua goi
enum SecState {
  plain,   // v1, khong ma hoa
  ok,      // v2, MIC dung
  badMic,  // v2, sai MIC: sai khoa hoac goi bi sua
}

class SensorValue {
  final double? temp;
  final double? rh;
  const SensorValue(this.temp, this.rh);
  bool get valid => temp != null && rh != null;
}

class GtmtPacket {
  final int version;
  final int seq;
  final SensorValue si;
  final SensorValue dht;
  final List<int> raw;       // manufacturer data (sau company ID)
  final SecState sec;
  final int? src;            // v2
  final int? ctr;            // v2
  final Uint8List? plain;    // v2: 9 byte ban ro sau giai ma

  const GtmtPacket(this.version, this.seq, this.si, this.dht, this.raw,
      {this.sec = SecState.plain, this.src, this.ctr, this.plain});

  bool get secure => version == kVerSecure;
  int get boot => (ctr ?? 0) >> 20;
  int get measSeq => (ctr ?? 0) & 0xFFFFF;

  /// Tra ve null neu khong phai goi cua GTMT
  static GtmtPacket? parse(Map<int, List<int>> msd, {List<int> key = kKeyL1}) {
    final d = msd[kCompanyId];
    if (d == null || d.isEmpty) return null;
    if (d[0] == kVerPlain && d.length >= kPacketLen) {
      return GtmtPacket(kVerPlain, d[1], _sensor(d, 2, (d[10] & 1) != 0),
          _sensor(d, 6, (d[10] & 2) != 0), List<int>.unmodifiable(d));
    }
    if (d[0] == kVerSecure && d.length >= kSecureLen) {
      final r = frameOpen(key, d.sublist(1, kSecureLen));
      if (r.error == FrameError.length || r.error == FrameError.version || r.type != kFtAdvSample) {
        return null;
      }
      const bad = SensorValue(null, null);
      final p = r.plain;
      return GtmtPacket(
        kVerSecure,
        r.ctr & 0xFFFFF,
        p == null ? bad : _sensor(p, 0, (p[8] & 1) != 0),
        p == null ? bad : _sensor(p, 4, (p[8] & 2) != 0),
        List<int>.unmodifiable(d),
        sec: r.ok ? SecState.ok : SecState.badMic,
        src: r.src,
        ctr: r.ctr,
        plain: p,
      );
    }
    return null;
  }

  static SensorValue _sensor(List<int> d, int off, bool ok) {
    final u = d[off] | (d[off + 1] << 8);
    final t = u >= 0x8000 ? u - 0x10000 : u;
    final h = d[off + 2] | (d[off + 3] << 8);
    if (!ok || t == 0x7FFF || h == 0xFFFF) return const SensorValue(null, null);
    return SensorValue(t / 100.0, h / 100.0);
  }

  static String hexOf(List<int> b) =>
      b.map((x) => x.toRadixString(16).padLeft(2, '0').toUpperCase()).join(' ');

  String get hex => 'FF FF ${hexOf(raw)}';
  String get srcHex => (src ?? 0).toRadixString(16).padLeft(4, '0').toUpperCase();
}
