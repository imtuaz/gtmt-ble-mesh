// loc_config.dart - Cau hinh he thong dinh vi: kich thuoc nha, vi tri beacon, phong,
// tham so loc/hieu chinh va van tay RSSI. Luu bang shared_preferences (JSON).
import 'dart:convert';

import 'package:shared_preferences/shared_preferences.dart';

import 'loc_math.dart';

enum LocMethod { trilateration, fingerprint }

class BeaconCfg {
  String name;        // ten quang ba, vd "GTMT-1A2B" ("" = chua gan)
  double x, y;        // vi tri dat beacon (m)
  double rssiAt1m;    // A: RSSI o 1 m (hieu chinh rieng tung beacon)

  BeaconCfg({this.name = '', required this.x, required this.y, this.rssiAt1m = -59});

  Vec2 get pos => Vec2(x, y);

  Map<String, dynamic> toJson() => {'name': name, 'x': x, 'y': y, 'a': rssiAt1m};
  static BeaconCfg fromJson(Map<String, dynamic> j) => BeaconCfg(
        name: j['name'] as String? ?? '',
        x: (j['x'] as num).toDouble(),
        y: (j['y'] as num).toDouble(),
        rssiAt1m: (j['a'] as num?)?.toDouble() ?? -59,
      );
}

class LocConfig {
  double width;        // chieu ngang khu vuc (m)
  double height;       // chieu doc (m)
  double gridStep;     // buoc luoi (m) - de lam tron toa do hien thi
  List<BeaconCfg> beacons;
  List<RoomRect> rooms;
  double pathLossN;    // he so suy hao n
  double kalmanQ;
  double kalmanR;
  double smoothing;    // he so lam muot vi tri (0..1, lon = bam nhanh)
  int timeoutS;        // beacon khong co goi moi qua thoi gian nay -> bo qua
  LocMethod method;
  int knnK;
  List<Fingerprint> fingerprints;

  LocConfig({
    required this.width,
    required this.height,
    required this.gridStep,
    required this.beacons,
    required this.rooms,
    this.pathLossN = 2.5,
    this.kalmanQ = 0.5,
    this.kalmanR = 8,
    this.smoothing = 0.35,
    this.timeoutS = 5,
    this.method = LocMethod.trilateration,
    this.knnK = 3,
    List<Fingerprint>? fingerprints,
  }) : fingerprints = fingerprints ?? [];

  /// Mac dinh giong hinh trong de: khu vuc vuong, 3 beacon o 3 goc, chia 4 phong
  factory LocConfig.defaults({double size = 4}) => LocConfig(
        width: size,
        height: size,
        gridStep: 1,
        beacons: [
          BeaconCfg(x: 0, y: size),
          BeaconCfg(x: size, y: size),
          BeaconCfg(x: size, y: 0),
        ],
        rooms: quadRooms(size, size),
      );

  /// Chia khu vuc thanh 4 phong nhu hinh trong de:
  ///   Phong 4 | Phong 3
  ///   --------+--------
  ///   Phong 1 | Phong 2
  static List<RoomRect> quadRooms(double w, double h) => [
        RoomRect('Phòng 1', 0, 0, w / 2, h / 2),
        RoomRect('Phòng 2', w / 2, 0, w, h / 2),
        RoomRect('Phòng 3', w / 2, h / 2, w, h),
        RoomRect('Phòng 4', 0, h / 2, w / 2, h),
      ];

  Map<String, dynamic> toJson() => {
        'w': width,
        'h': height,
        'step': gridStep,
        'beacons': beacons.map((b) => b.toJson()).toList(),
        'rooms': rooms.map((r) => r.toJson()).toList(),
        'n': pathLossN,
        'q': kalmanQ,
        'r': kalmanR,
        'smooth': smoothing,
        'timeout': timeoutS,
        'method': method.name,
        'k': knnK,
        'fp': fingerprints.map((f) => f.toJson()).toList(),
      };

  static LocConfig fromJson(Map<String, dynamic> j) {
    List<T> list<T>(String key, T Function(Map<String, dynamic>) f) =>
        ((j[key] as List?) ?? []).map((e) => f(e as Map<String, dynamic>)).toList();
    return LocConfig(
      width: (j['w'] as num).toDouble(),
      height: (j['h'] as num).toDouble(),
      gridStep: (j['step'] as num?)?.toDouble() ?? 1,
      beacons: list('beacons', BeaconCfg.fromJson),
      rooms: list('rooms', RoomRect.fromJson),
      pathLossN: (j['n'] as num?)?.toDouble() ?? 2.5,
      kalmanQ: (j['q'] as num?)?.toDouble() ?? 0.5,
      kalmanR: (j['r'] as num?)?.toDouble() ?? 8,
      smoothing: (j['smooth'] as num?)?.toDouble() ?? 0.35,
      timeoutS: (j['timeout'] as num?)?.toInt() ?? 5,
      method: LocMethod.values.firstWhere((m) => m.name == j['method'], orElse: () => LocMethod.trilateration),
      knnK: (j['k'] as num?)?.toInt() ?? 3,
      fingerprints: list('fp', Fingerprint.fromJson),
    );
  }

  static const _key = 'loc_config_v1';

  static Future<LocConfig> load() async {
    try {
      final sp = await SharedPreferences.getInstance();
      final s = sp.getString(_key);
      if (s != null) return fromJson(jsonDecode(s) as Map<String, dynamic>);
    } catch (_) {
      // cau hinh hong -> dung mac dinh
    }
    return LocConfig.defaults();
  }

  Future<void> save() async {
    final sp = await SharedPreferences.getInstance();
    await sp.setString(_key, jsonEncode(toJson()));
  }
}
