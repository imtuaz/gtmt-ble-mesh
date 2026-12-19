// loc_math.dart - Thuat toan dinh vi (thuan Dart, khong phu thuoc Flutter -> unit test duoc).
//
//  1. Loc RSSI bang bo loc Kalman 1 chieu (RSSI dao dong +-5..10 dB giua cac goi)
//  2. RSSI -> khoang cach theo mo hinh suy hao log-distance:
//        RSSI(d) = A - 10 n log10(d)   =>   d = 10^((A - RSSI) / (10 n))
//     A = RSSI do duoc o 1 m (hieu chinh), n = he so suy hao moi truong (2 = khong gian tu do,
//     2.5..4 trong nha)
//  3. Trilateration: tim diem p lam nho nhat  sum w_i (|p - b_i| - d_i)^2
//     (binh phuong toi thieu co trong so, giai lap Gauss-Newton). Trong so w_i = 1/d_i^2
//     vi beacon cang xa thi sai so khoang cach cang lon.
//  4. Fingerprinting (KNN): so vector RSSI hien tai voi cac mau da ghi tai diem biet truoc,
//     lay trung binh co trong so cua k mau gan nhat.
//  5. Tra vi tri ra phong theo ban do (hinh chu nhat).
import 'dart:math' as math;

class Vec2 {
  final double x, y;
  const Vec2(this.x, this.y);
  Vec2 operator +(Vec2 o) => Vec2(x + o.x, y + o.y);
  Vec2 operator -(Vec2 o) => Vec2(x - o.x, y - o.y);
  Vec2 operator *(double k) => Vec2(x * k, y * k);
  double dist(Vec2 o) => math.sqrt((x - o.x) * (x - o.x) + (y - o.y) * (y - o.y));
  Map<String, dynamic> toJson() => {'x': x, 'y': y};
  static Vec2 fromJson(Map<String, dynamic> j) => Vec2((j['x'] as num).toDouble(), (j['y'] as num).toDouble());
  @override
  String toString() => '(${x.toStringAsFixed(2)}, ${y.toStringAsFixed(2)})';
}

/// RSSI (dBm) -> khoang cach (m)
double rssiToDistance(double rssi, double rssiAt1m, double n) {
  final d = math.pow(10, (rssiAt1m - rssi) / (10 * n)).toDouble();
  return d.clamp(0.1, 50.0);
}

/// Hieu chinh he so suy hao n tu 2 lan do: A (o 1 m) va RSSI o khoang cach d (m)
double calibrateN(double rssiAt1m, double rssiAtD, double d) {
  if (d <= 1.05) throw ArgumentError('Khoảng cách đo phải lớn hơn 1 m');
  final n = (rssiAt1m - rssiAtD) / (10 * math.log(d) / math.ln10);
  return n.clamp(1.5, 6.0);
}

/// Bo loc Kalman 1 chieu cho RSSI (mo hinh: gia tri that gan nhu khong doi)
///  q: nhieu qua trinh (lon -> bam nhanh khi nguoi di chuyen)
///  r: nhieu do (lon -> muot hon nhung tre hon)
class Kalman1D {
  double q, r;
  double? x;   // uoc luong
  double p = 1; // phuong sai uoc luong

  Kalman1D({this.q = 0.5, this.r = 8});

  double update(double z) {
    if (x == null) {
      x = z;
      p = r;
      return z;
    }
    p += q;                    // du doan
    final k = p / (p + r);     // he so Kalman
    x = x! + k * (z - x!);     // cap nhat
    p = (1 - k) * p;
    return x!;
  }

  void reset() {
    x = null;
    p = 1;
  }
}

/// 1 phep do khoang cach toi 1 beacon
class RangeMeas {
  final Vec2 beacon;
  final double d;
  const RangeMeas(this.beacon, this.d);
}

/// Trung binh co trong so 1/d^2 cua vi tri cac beacon (dung lam diem bat dau / du phong)
Vec2? weightedCentroid(List<RangeMeas> m) {
  if (m.isEmpty) return null;
  double sx = 0, sy = 0, sw = 0;
  for (final r in m) {
    final w = 1 / math.max(r.d * r.d, 0.01);
    sx += r.beacon.x * w;
    sy += r.beacon.y * w;
    sw += w;
  }
  return Vec2(sx / sw, sy / sw);
}

/// Trilateration bang binh phuong toi thieu co trong so (Gauss-Newton).
/// Can >= 3 beacon de co nghiem dung; voi 1-2 beacon tra ve trong tam co trong so.
Vec2? trilaterate(List<RangeMeas> m, {int iterations = 40}) {
  if (m.isEmpty) return null;
  var p = weightedCentroid(m)!;
  if (m.length < 3) return p;

  for (var it = 0; it < iterations; it++) {
    // Giai he chuan (J^T W J) dp = -J^T W r, voi r_i = |p - b_i| - d_i, J_i = (p - b_i)/|p - b_i|
    double a11 = 0, a12 = 0, a22 = 0, g1 = 0, g2 = 0;
    for (final r in m) {
      final dx = p.x - r.beacon.x, dy = p.y - r.beacon.y;
      final dist = math.max(math.sqrt(dx * dx + dy * dy), 1e-6);
      final jx = dx / dist, jy = dy / dist;
      final res = dist - r.d;
      final w = 1 / math.max(r.d * r.d, 0.01);
      a11 += w * jx * jx;
      a12 += w * jx * jy;
      a22 += w * jy * jy;
      g1 += w * jx * res;
      g2 += w * jy * res;
    }
    // Them mot chut "damping" (Levenberg-Marquardt) de on dinh khi cac beacon gan thang hang
    const lambda = 1e-3;
    a11 += lambda;
    a22 += lambda;
    final det = a11 * a22 - a12 * a12;
    if (det.abs() < 1e-12) break;
    final sx = -(a22 * g1 - a12 * g2) / det;
    final sy = -(-a12 * g1 + a11 * g2) / det;
    p = Vec2(p.x + sx, p.y + sy);
    if (sx * sx + sy * sy < 1e-8) break;
  }
  return p;
}

Vec2 clampTo(Vec2 p, double w, double h) => Vec2(p.x.clamp(0.0, w), p.y.clamp(0.0, h));

/// Lam tron toa do ve nut luoi gan nhat (vd: (1.12, 2.87) -> (1, 3) voi buoc 1 m)
Vec2 snapToGrid(Vec2 p, double step) =>
    Vec2((p.x / step).roundToDouble() * step, (p.y / step).roundToDouble() * step);

class RoomRect {
  String name;
  double x0, y0, x1, y1;
  RoomRect(this.name, this.x0, this.y0, this.x1, this.y1);

  bool contains(Vec2 p) =>
      p.x >= math.min(x0, x1) && p.x <= math.max(x0, x1) && p.y >= math.min(y0, y1) && p.y <= math.max(y0, y1);

  /// Khoang cach tu diem toi hinh chu nhat (0 neu nam trong)
  double distanceTo(Vec2 p) {
    final dx = math.max(math.max(math.min(x0, x1) - p.x, 0), p.x - math.max(x0, x1));
    final dy = math.max(math.max(math.min(y0, y1) - p.y, 0), p.y - math.max(y0, y1));
    return math.sqrt(dx * dx + dy * dy);
  }

  Map<String, dynamic> toJson() => {'name': name, 'x0': x0, 'y0': y0, 'x1': x1, 'y1': y1};
  static RoomRect fromJson(Map<String, dynamic> j) => RoomRect(
        j['name'] as String,
        (j['x0'] as num).toDouble(),
        (j['y0'] as num).toDouble(),
        (j['x1'] as num).toDouble(),
        (j['y1'] as num).toDouble(),
      );
}

/// Phong chua diem p. Diem nam tren ranh gioi -> phong dau tien trong danh sach.
/// Ngoai moi phong -> phong gan nhat.
RoomRect? roomAt(List<RoomRect> rooms, Vec2 p) {
  if (rooms.isEmpty) return null;
  for (final r in rooms) {
    if (r.contains(p)) return r;
  }
  RoomRect best = rooms.first;
  for (final r in rooms) {
    if (r.distanceTo(p) < best.distanceTo(p)) best = r;
  }
  return best;
}

/// Mau van tay RSSI ghi tai 1 diem biet truoc
class Fingerprint {
  final Vec2 pos;
  final Map<String, double> rssi; // ten beacon -> RSSI trung binh
  const Fingerprint(this.pos, this.rssi);

  Map<String, dynamic> toJson() => {'pos': pos.toJson(), 'rssi': rssi};
  static Fingerprint fromJson(Map<String, dynamic> j) => Fingerprint(
        Vec2.fromJson(j['pos'] as Map<String, dynamic>),
        (j['rssi'] as Map<String, dynamic>).map((k, v) => MapEntry(k, (v as num).toDouble())),
      );
}

/// Gia tri gan cho beacon khong nghe thay khi so sanh van tay
const double kMissingRssi = -105;

double fingerprintDistance(Map<String, double> a, Map<String, double> b) {
  final keys = {...a.keys, ...b.keys};
  double s = 0;
  for (final k in keys) {
    final d = (a[k] ?? kMissingRssi) - (b[k] ?? kMissingRssi);
    s += d * d;
  }
  return math.sqrt(s);
}

/// KNN co trong so: trung binh vi tri cua k mau gan nhat, trong so 1/khoang cach
Vec2? knnLocate(List<Fingerprint> db, Map<String, double> live, {int k = 3}) {
  if (db.isEmpty || live.isEmpty) return null;
  final ranked = db.map((f) => MapEntry(f, fingerprintDistance(f.rssi, live))).toList()
    ..sort((a, b) => a.value.compareTo(b.value));
  final top = ranked.take(math.min(k, ranked.length)).toList();
  if (top.first.value < 1e-6) return top.first.key.pos; // trung khop hoan toan
  double sx = 0, sy = 0, sw = 0;
  for (final e in top) {
    final w = 1 / e.value;
    sx += e.key.pos.x * w;
    sy += e.key.pos.y * w;
    sw += w;
  }
  return Vec2(sx / sw, sy / sw);
}
