// Dung man hinh Dinh vi + Cai dat voi du lieu gia, bat loi giao dien (tran chu, exception).
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:gtmt_scanner/gtmt_packet.dart';
import 'package:gtmt_scanner/positioning/loc_setup_page.dart';
import 'package:gtmt_scanner/positioning/locate_page.dart';
import 'package:gtmt_scanner/positioning/locator.dart';
import 'package:gtmt_scanner/scan_service.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  testWidgets('Man hinh dinh vi hien vi tri, beacon va trang cai dat', (tester) async {
    SharedPreferences.setMockInitialValues({});
    tester.view.physicalSize = const Size(1080, 2400);
    tester.view.devicePixelRatio = 2.75;
    addTearDown(tester.view.reset);

    final loc = Locator(ScanService.instance);
    await tester.runAsync(loc.init);
    final names = ['GTMT-AAAA', 'GTMT-BBBB', 'GTMT-CCCC'];
    for (var i = 0; i < 3; i++) {
      loc.cfg.beacons[i].name = names[i];
    }
    // Gia lap goi quang ba: nguoi dung o (1, 3)
    final pkt = GtmtPacket.parse({
      0xFFFF: [1, 7, 0xB4, 0x0A, 0x64, 0x19, 0x18, 0x0B, 0x2C, 0x19, 3],
    })!;
    final rssi = [-60, -68, -70];

    await tester.pumpWidget(MaterialApp(home: LocatePage(loc: loc)));
    // day su kien RSSI vao locator
    for (var k = 0; k < 10; k++) {
      for (var i = 0; i < 3; i++) {
        loc.debugInject(RssiEvent(names[i], rssi[i], DateTime.now(), pkt));
      }
    }
    for (var k = 0; k < 5; k++) {
      loc.debugCompute();
    }
    await tester.pump();
    // ignore: avoid_print
    print('Vi tri uoc luong: ${loc.result.smooth} -> ${loc.result.room?.name}');

    expect(find.text('Bạn đang ở'), findsOneWidget);
    expect(find.textContaining('Phòng'), findsWidgets);
    expect(find.text('GTMT-AAAA'), findsOneWidget);
    expect(find.textContaining('27.'), findsWidgets);

    // cham vao ban do -> hien nut ghi van tay / do sai so
    await tester.tap(find.byKey(const ValueKey('loc-map')));
    await tester.pump();
    expect(find.text('Ghi vân tay (6 s)', skipOffstage: false), findsOneWidget);

    // mo trang cai dat
    await tester.pumpWidget(MaterialApp(home: LocSetupPage(loc: loc)));
    await tester.pump();
    expect(find.text('Cài đặt định vị'), findsOneWidget);
    expect(find.text('Hiệu chỉnh 1 m'), findsWidgets);
    await tester.drag(find.byType(ListView), const Offset(0, -3000));
    await tester.pump();

    loc.dispose();
  });
}
