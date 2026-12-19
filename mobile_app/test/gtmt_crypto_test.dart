// Kiem tra ban Dart khop 100% voi thu vien C (firmware/common/gtmt_crypto.c).
// Goi mau duoc tao bang chuong trinh C dung gtmt_frame_seal() voi khoa demo 00 01 .. 0F.
import 'package:flutter_test/flutter_test.dart';
import 'package:gtmt_scanner/gtmt_crypto.dart';
import 'package:gtmt_scanner/gtmt_packet.dart';

List<int> hex(String s) =>
    [for (int i = 0; i < s.length; i += 2) int.parse(s.substring(i, i + 2), radix: 16)];

/// Khoa demo cong khai, khong phu thuoc gtmt_keys.dart
const demoKey = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15];

void main() {
  test('AES-128 FIPS-197 C.1', () {
    final aes = Aes128(hex('000102030405060708090a0b0c0d0e0f'));
    expect(aes.encryptBlock(hex('00112233445566778899aabbccddeeff')),
        hex('69c4e0d86a7b0430d8cdb78070b4c55a'));
  });

  test('AES-CCM RFC 3610 packet vector #1 (tag 8)', () {
    final key = hex('C0C1C2C3C4C5C6C7C8C9CACBCCCDCECF');
    final nonce = hex('00000003020100A0A1A2A3A4A5');
    final aad = hex('0001020304050607');
    final pt = hex('08090A0B0C0D0E0F101112131415161718191A1B1C1D1E');
    expect(ccmEncrypt(key, nonce, aad, pt, 8),
        hex('588C979A61C663D2F066D0C2C0F989806D5F6B61DAC38417E8D12CFDF926E0'));
  });

  // Sinh tu C: T1=27.34 H1=65.12 T2=-1.50 H2=70.01 status=3, src=BD35, ctr=(5<<20)|42
  const okFrame = '11BD350050002A82922FC95E594FDC67813EAA37';
  // Khong cam cam bien: status=0, ctr=(5<<20)|43
  const noSensor = '11BD350050002BCA5DE6687BBA69CAEB5E3DA2B0';

  test('giai ma goi do C tao', () {
    final p = GtmtPacket.parse({0xFFFF: [2, ...hex(okFrame)]}, key: demoKey)!;
    expect(p.sec, SecState.ok);
    expect(p.src, 0xBD35);
    expect(p.boot, 5);
    expect(p.measSeq, 42);
    expect(p.si.temp, 27.34);
    expect(p.si.rh, 65.12);
    expect(p.dht.temp, -1.5);
    expect(p.dht.rh, 70.01);
  });

  test('goi khong co cam bien -> MIC dung, ca 2 cam bien loi', () {
    final p = GtmtPacket.parse({0xFFFF: [2, ...hex(noSensor)]}, key: demoKey)!;
    expect(p.sec, SecState.ok);
    expect(p.measSeq, 43);
    expect(p.si.valid, false);
    expect(p.dht.valid, false);
  });

  test('sua 1 bit -> sai MIC', () {
    for (int i = 0; i < 20; i++) {
      final f = hex(okFrame);
      f[i] ^= 0x01;
      final p = GtmtPacket.parse({0xFFFF: [2, ...f]}, key: demoKey);
      if (i == 0) {
        expect(p, isNull); // doi version/type -> khong phai goi GTMT
      } else {
        expect(p!.sec, SecState.badMic, reason: 'byte $i');
      }
    }
  });

  test('sai khoa (byte 0 = 0xFB, nhu ban SAI_KHOA) -> sai MIC', () {
    final wrong = [...demoKey]..[0] = 0xFB;
    final f = frameSeal(wrong, kFtAdvSample, 0xBD35, 100, List.filled(9, 0));
    expect(GtmtPacket.parse({0xFFFF: [2, ...f]}, key: demoKey)!.sec, SecState.badMic);
  });

  test('seal Dart == seal C', () {
    final f = frameSeal(demoKey, kFtAdvSample, 0xBD35, (5 << 20) | 43, List.filled(9, 0));
    expect(f, hex(noSensor));
  });
}
