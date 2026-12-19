// Kiem thu thuat toan dinh vi: flutter test test/loc_math_test.dart
import 'dart:math' as math;

import 'package:flutter_test/flutter_test.dart';
import 'package:gtmt_scanner/positioning/loc_config.dart';
import 'package:gtmt_scanner/positioning/loc_math.dart';

void main() {
  const beacons = [Vec2(0, 4), Vec2(4, 4), Vec2(4, 0)];

  group('RSSI <-> khoang cach', () {
    test('tai 1 m thi d = 1', () {
      expect(rssiToDistance(-59, -59, 2.5), closeTo(1.0, 1e-9));
    });
    test('n = 2: yeu di 20 dB -> xa gap 10 lan', () {
      expect(rssiToDistance(-79, -59, 2), closeTo(10.0, 1e-9));
    });
    test('hieu chinh n khop voi mo hinh', () {
      // RSSI o 3 m voi n = 3: -59 - 30 log10(3)
      final r3 = -59 - 30 * math.log(3) / math.ln10;
      expect(calibrateN(-59, r3, 3), closeTo(3.0, 1e-9));
    });
    test('hieu chinh n bao loi neu d <= 1 m', () {
      expect(() => calibrateN(-59, -60, 1), throwsArgumentError);
    });
  });

  group('Kalman', () {
    test('hoi tu ve gia tri that va giam dao dong', () {
      final kf = Kalman1D(q: 0.1, r: 10);
      final rnd = math.Random(1);
      double last = 0;
      for (var i = 0; i < 300; i++) {
        last = kf.update(-70 + (rnd.nextDouble() - 0.5) * 16); // nhieu +-8 dB
      }
      expect(last, closeTo(-70, 2.5));
    });
  });

  group('Trilateration', () {
    for (final truth in const [Vec2(1, 3), Vec2(2, 2), Vec2(3, 1), Vec2(0.5, 0.5), Vec2(3.5, 3.5)]) {
      test('khoang cach chinh xac -> dung vi tri $truth', () {
        final m = beacons.map((b) => RangeMeas(b, b.dist(truth))).toList();
        final p = trilaterate(m)!;
        expect(p.dist(truth), lessThan(0.01));
      });
    }

    test('khoang cach nhieu 10% -> sai so nho', () {
      const truth = Vec2(1, 3);
      final noise = [1.1, 0.9, 1.08];
      final m = [for (var i = 0; i < 3; i++) RangeMeas(beacons[i], beacons[i].dist(truth) * noise[i])];
      final p = trilaterate(m)!;
      expect(p.dist(truth), lessThan(0.6));
    });

    test('1 beacon -> tra ve vi tri beacon, 0 beacon -> null', () {
      expect(trilaterate([const RangeMeas(Vec2(4, 0), 2)])!.dist(const Vec2(4, 0)), lessThan(1e-9));
      expect(trilaterate([]), isNull);
    });

    test('dung ngay tai beacon (d ~ 0) khong bi loi chia 0', () {
      final m = [const RangeMeas(Vec2(0, 4), 0.1), const RangeMeas(Vec2(4, 4), 4), RangeMeas(const Vec2(4, 0), math.sqrt(32))];
      final p = trilaterate(m)!;
      expect(p.x.isFinite && p.y.isFinite, isTrue);
      expect(p.dist(const Vec2(0, 4)), lessThan(0.3));
    });
  });

  group('Ban do phong', () {
    final rooms = LocConfig.quadRooms(4, 4);
    test('toa do -> dung phong nhu hinh trong de', () {
      expect(roomAt(rooms, const Vec2(1, 1))!.name, 'Phòng 1');
      expect(roomAt(rooms, const Vec2(3, 1))!.name, 'Phòng 2');
      expect(roomAt(rooms, const Vec2(3, 3))!.name, 'Phòng 3');
      expect(roomAt(rooms, const Vec2(1, 3))!.name, 'Phòng 4');
    });
    test('ngoai khu vuc -> phong gan nhat', () {
      expect(roomAt(rooms, const Vec2(-1, 5))!.name, 'Phòng 4');
    });
    test('lam tron theo luoi', () {
      final s = snapToGrid(const Vec2(1.12, 2.87), 1);
      expect([s.x, s.y], [1, 3]);
    });
  });

  group('Van tay KNN', () {
    final db = [
      const Fingerprint(Vec2(1, 1), {'A': -80, 'B': -85, 'C': -65}),
      const Fingerprint(Vec2(3, 1), {'A': -85, 'B': -75, 'C': -60}),
      const Fingerprint(Vec2(3, 3), {'A': -78, 'B': -60, 'C': -72}),
      const Fingerprint(Vec2(1, 3), {'A': -60, 'B': -75, 'C': -82}),
    ];
    test('trung khop hoan toan -> dung diem', () {
      expect(knnLocate(db, {'A': -60, 'B': -75, 'C': -82}, k: 3)!.dist(const Vec2(1, 3)), lessThan(1e-9));
    });
    test('gan 1 mau -> ket qua lech ve mau do', () {
      final p = knnLocate(db, {'A': -62, 'B': -74, 'C': -80}, k: 3)!;
      expect(roomAt(LocConfig.quadRooms(4, 4), p)!.name, 'Phòng 4');
    });
    test('thieu beacon van tinh duoc', () {
      expect(knnLocate(db, {'A': -61}, k: 1), isNotNull);
    });
  });

  group('Luu cau hinh', () {
    test('JSON di va ve giu nguyen', () {
      final c = LocConfig.defaults(size: 5);
      c.beacons[0].name = 'GTMT-1A2B';
      c.fingerprints.add(const Fingerprint(Vec2(1, 2), {'GTMT-1A2B': -70.5}));
      c.method = LocMethod.fingerprint;
      final d = LocConfig.fromJson(c.toJson());
      expect(d.width, 5);
      expect(d.beacons[0].name, 'GTMT-1A2B');
      expect(d.rooms.length, 4);
      expect(d.fingerprints.single.rssi['GTMT-1A2B'], -70.5);
      expect(d.method, LocMethod.fingerprint);
    });
  });

  test('Mo phong ca he thong: RSSI nhieu -> loc -> trilateration -> dung phong', () {
    // Mo phong 20 diem, moi diem 30 goi tu moi beacon, nhieu Gauss sigma = 4 dB
    final rnd = math.Random(42);
    double gauss() {
      final u = 1 - rnd.nextDouble(), v = rnd.nextDouble();
      return math.sqrt(-2 * math.log(u)) * math.cos(2 * math.pi * v);
    }

    final rooms = LocConfig.quadRooms(4, 4);
    var hit = 0, total = 0;
    var errSum = 0.0;
    for (var i = 0; i < 20; i++) {
      final truth = Vec2(0.5 + rnd.nextDouble() * 3, 0.5 + rnd.nextDouble() * 3);
      // bo qua diem sat ranh gioi phong (ranh gioi chi mang tinh tuong doi)
      if ((truth.x - 2).abs() < 0.4 || (truth.y - 2).abs() < 0.4) continue;
      final kfs = [for (final _ in beacons) Kalman1D(q: 0.5, r: 8)];
      final rssi = List<double>.filled(3, 0);
      for (var s = 0; s < 30; s++) {
        for (var b = 0; b < 3; b++) {
          final d = math.max(beacons[b].dist(truth), 0.1);
          final ideal = -59 - 25 * math.log(d) / math.ln10;
          rssi[b] = kfs[b].update(ideal + 4 * gauss());
        }
      }
      final m = [for (var b = 0; b < 3; b++) RangeMeas(beacons[b], rssiToDistance(rssi[b], -59, 2.5))];
      final p = clampTo(trilaterate(m)!, 4, 4);
      errSum += p.dist(truth);
      total++;
      if (roomAt(rooms, p) == roomAt(rooms, truth)) hit++;
    }
    // ignore: avoid_print
    print('Mo phong: $total diem, sai so TB ${(errSum / total).toStringAsFixed(2)} m, dung phong $hit/$total');
    expect(hit / total, greaterThanOrEqualTo(0.7));
  });
}
