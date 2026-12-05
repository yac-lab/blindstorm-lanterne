import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/material.dart';

import 'feed.dart';

const background = Color(0xff090b10);
const panel = Color(0xff11151e);
const border = Color(0xff1f2736);
const cyan = Color(0xff38bdf8);
const emerald = Color(0xff10b981);
const amber = Color(0xfff59e0b);
const alertRed = Color(0xffef4444);
const ink = Color(0xffe2e8f0);
const muted = Color(0xff94a3b8);
const numericStyle = TextStyle(
  fontFamily: 'NotoSans',
  fontFeatures: [FontFeature.tabularFigures()],
);

ThemeData tacticalTheme() {
  final base = ThemeData(
    brightness: Brightness.dark,
    fontFamily: 'NotoSans',
    scaffoldBackgroundColor: background,
    colorScheme: const ColorScheme.dark(
      primary: cyan,
      secondary: emerald,
      surface: panel,
      onSurface: ink,
      error: amber,
    ),
  );
  return base.copyWith(
    textTheme: base.textTheme
        .apply(bodyColor: ink, displayColor: ink)
        .merge(
          const TextTheme(
            displayLarge: numericStyle,
            displayMedium: numericStyle,
            displaySmall: numericStyle,
            headlineLarge: numericStyle,
            headlineMedium: numericStyle,
            headlineSmall: numericStyle,
            titleLarge: numericStyle,
            titleMedium: numericStyle,
            titleSmall: numericStyle,
            bodyLarge: numericStyle,
            bodyMedium: numericStyle,
            bodySmall: numericStyle,
            labelLarge: numericStyle,
            labelMedium: numericStyle,
            labelSmall: numericStyle,
          ),
        ),
    dividerColor: border,
    inputDecorationTheme: const InputDecorationTheme(
      border: OutlineInputBorder(borderSide: BorderSide(color: border)),
      enabledBorder: OutlineInputBorder(borderSide: BorderSide(color: border)),
      isDense: true,
    ),
    expansionTileTheme: const ExpansionTileThemeData(
      shape: Border(),
      collapsedShape: Border(),
      iconColor: cyan,
      collapsedIconColor: muted,
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        side: const BorderSide(color: border),
        minimumSize: const Size(48, 48),
      ),
    ),
  );
}

(String, Color, IconData) detection(Reading? reading) =>
    switch (reading?.state) {
      'confirmed' => ('Alerte confirmée', alertRed, Icons.error_outline),
      _ when reading?.radarLost == true => (
        'Radar sans signal',
        amber,
        Icons.sensors_off,
      ),
      'suspect' => ('Présence suspectée', amber, Icons.warning_amber_rounded),
      'idle' => ('Zone calme', emerald, Icons.check_circle_outline),
      _ => ('En attente', muted, Icons.sensors_outlined),
    };

/// Gravité des ondes du scope : couleur, période de propagation et épaisseur.
/// Le rouge reste réservé à l’alerte confirmée ; l’ambre couvre la présence
/// suspectée et le choc piézo au-dessus du seuil (`flags & 0x08`).
(String, Color, Duration, double) rippleTone(Reading? reading) {
  if (reading?.state == 'confirmed') {
    return (
      'Alerte confirmée',
      alertRed,
      const Duration(milliseconds: 1200),
      2.4,
    );
  }
  final shock = ((reading?.flags ?? 0) & 0x08) != 0;
  if (reading?.state == 'suspect' || shock) {
    return (
      shock ? 'Vibration forte' : 'Présence suspectée',
      amber,
      const Duration(milliseconds: 2000),
      1.8,
    );
  }
  return ('Veille', emerald, const Duration(milliseconds: 3200), 1.2);
}

/// Surveillance de la liaison Série, calculée côté interface sans toucher au
/// flux : âge de la dernière trame, silence au-delà de [staleAfter] et trames
/// manquantes déduites des trous de `seq` (radio LoRa ou file de la Sonde).
class LinkMonitor extends ChangeNotifier {
  LinkMonitor({DateTime Function()? clock}) : _clock = clock ?? DateTime.now;

  static const staleAfter = Duration(seconds: 6);
  static const _seqModulo = 0x10000;
  static const _maxGap = 1000; // au-delà : Sonde redémarrée ou trame étrangère
  static const _minFramesForLoss = 10;

  final DateTime Function() _clock;
  Timer? _ticker;
  Reading? _reading;
  DateTime? _lastAt;
  int? _lastSeq;
  int _received = 0;
  int _missing = 0;
  bool _live = false;

  bool get live => _live;

  /// Âge de la dernière trame reçue, ou `null` sans trame.
  Duration? get age => _lastAt == null ? null : _clock().difference(_lastAt!);

  /// Liaison active mais muette : l’état affiché n’est plus actuel.
  bool get stale => _live && _lastAt != null && age! >= staleAfter;

  /// Part de trames manquantes (en %), dès [_minFramesForLoss] trames attendues.
  double? get lossPct {
    final expected = _received + _missing;
    return !_live || expected < _minFramesForLoss
        ? null
        : 100 * _missing / expected;
  }

  /// Nous observons chaque mise à jour du flux (Série uniquement).
  void update(Reading? reading, {required bool live}) {
    if (live != _live) {
      _live = live;
      _reset();
      _ticker?.cancel();
      _ticker = live
          ? Timer.periodic(const Duration(seconds: 1), (_) => notifyListeners())
          : null;
    }
    if (!live || reading == null || identical(reading, _reading)) {
      _reading = reading;
      return;
    }
    _reading = reading;
    _lastAt = _clock();
    final seq = reading.seq;
    if (seq == null) return;
    final last = _lastSeq;
    if (last != null) {
      final gap = (seq - last) % _seqModulo;
      if (gap == 0) return; // trame répétée
      if (gap <= _maxGap) {
        _missing += gap - 1;
      } else {
        _received = 0;
        _missing = 0;
      }
    }
    _lastSeq = seq;
    _received++;
  }

  void _reset() {
    _reading = null;
    _lastAt = null;
    _lastSeq = null;
    _received = 0;
    _missing = 0;
  }

  @override
  void dispose() {
    _ticker?.cancel();
    super.dispose();
  }
}

/// Pastille de connexion : voyant pulsant à chaque nouvelle trame, âge de la
/// dernière trame et trames manquantes, d’après le [LinkMonitor] partagé.
class LiveBadge extends StatefulWidget {
  const LiveBadge({
    required this.label,
    required this.reading,
    required this.link,
    super.key,
  });
  final String label;
  final Reading? reading;
  final LinkMonitor link;

  @override
  State<LiveBadge> createState() => _LiveBadgeState();
}

class _LiveBadgeState extends State<LiveBadge>
    with SingleTickerProviderStateMixin {
  late final pulse = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 900),
    value: 1,
  );

  @override
  void didUpdateWidget(LiveBadge oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (widget.link.live &&
        widget.reading != null &&
        !identical(widget.reading, oldWidget.reading) &&
        !MediaQuery.disableAnimationsOf(context)) {
      pulse.forward(from: 0);
    }
  }

  @override
  void dispose() {
    pulse.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final link = widget.link;
    final live = link.live;
    final age = link.age;
    final stale = age == null || link.stale;
    final loss = link.lossPct;
    final dot = !live ? muted : (stale ? amber : emerald);
    final lossText = loss == null
        ? ''
        : ' · pertes ${loss.toStringAsFixed(0)} %';
    final status = !live
        ? null
        : age == null
        ? 'LIVE · en attente'
        : '${stale ? 'SILENCE' : 'LIVE'} · ${age.inSeconds} s$lossText';
    return Semantics(
      label: status == null
          ? widget.label
          : '${widget.label}, ${stale ? 'aucune trame récente' : 'connectée'}, dernière trame il y a ${age?.inSeconds ?? '—'} secondes'
                '${loss == null ? '' : ', ${loss.toStringAsFixed(0)} % de trames manquantes'}',
      excludeSemantics: true,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
        decoration: BoxDecoration(
          border: Border.all(color: live && !stale ? emerald : border),
          borderRadius: BorderRadius.circular(4),
        ),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            SizedBox.square(
              dimension: 14,
              child: AnimatedBuilder(
                animation: pulse,
                builder: (context, _) => CustomPaint(
                  painter: _PulsePainter(
                    color: dot,
                    progress: live && !stale ? pulse.value : 1,
                  ),
                ),
              ),
            ),
            const SizedBox(width: 8),
            Text(
              widget.label,
              style: const TextStyle(
                color: cyan,
                fontSize: 10,
                fontWeight: FontWeight.w600,
                letterSpacing: .6,
              ),
            ),
            if (status != null) ...[
              const SizedBox(width: 8),
              Text(
                status,
                style: TextStyle(
                  color: stale ? amber : emerald,
                  fontSize: 10,
                  fontWeight: FontWeight.w700,
                  letterSpacing: .6,
                ),
              ),
            ],
          ],
        ),
      ),
    );
  }
}

class _PulsePainter extends CustomPainter {
  const _PulsePainter({required this.color, required this.progress});
  final Color color;
  final double progress;

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    if (progress < 1) {
      canvas.drawCircle(
        center,
        3 + progress * 4,
        Paint()..color = color.withValues(alpha: (1 - progress) * .55),
      );
    }
    canvas.drawCircle(center, 3.5, Paint()..color = color);
  }

  @override
  bool shouldRepaint(_PulsePainter oldDelegate) =>
      color != oldDelegate.color || progress != oldDelegate.progress;
}

/// Statut IMU compact : ambre maintenu ~2 s après un mouvement de la Sonde
/// (`flags & 0x01` à 0), pour que le filtrage reste lisible entre deux trames.
class ImuIndicator extends StatefulWidget {
  const ImuIndicator({required this.reading, this.stale = false, super.key});
  final Reading? reading;

  /// Liaison muette : l’état IMU reçu n’est plus actuel.
  final bool stale;

  @override
  State<ImuIndicator> createState() => _ImuIndicatorState();
}

class _ImuIndicatorState extends State<ImuIndicator> {
  static const hold = Duration(seconds: 2);
  Timer? _release;
  bool _held = false;

  @override
  void initState() {
    super.initState();
    _track();
  }

  @override
  void didUpdateWidget(ImuIndicator oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (!identical(widget.reading, oldWidget.reading)) _track();
  }

  void _track() {
    if (widget.reading?.imuStable != false) return;
    _held = true;
    _release?.cancel();
    _release = Timer(hold, () {
      if (mounted) setState(() => _held = false);
    });
  }

  @override
  void dispose() {
    _release?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final imu = widget.reading?.imuStable;
    final (text, color, icon) = widget.stale
        ? ('IMU · inconnue (liaison muette)', muted, Icons.sensors_off_outlined)
        : imu == false || _held
        ? ('Mouvement sonde · filtrage IMU', amber, Icons.vibration)
        : imu == true
        ? ('IMU · Sonde immobile', emerald, Icons.check_circle_outline)
        : ('IMU · non fournie', muted, Icons.sensors_off_outlined);
    return Semantics(
      liveRegion: true,
      label: text,
      excludeSemantics: true,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
        decoration: BoxDecoration(
          border: Border.all(color: color == muted ? border : color),
          borderRadius: BorderRadius.circular(4),
        ),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(icon, color: color, size: 14),
            const SizedBox(width: 6),
            Text(
              text,
              style: TextStyle(
                color: color,
                fontSize: 10,
                fontWeight: FontWeight.w600,
                letterSpacing: .6,
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class Surface extends StatelessWidget {
  const Surface({required this.child, this.edge, super.key});
  final Widget child;
  final Color? edge;

  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.all(18),
    decoration: BoxDecoration(
      color: panel,
      border: Border.all(color: edge ?? border),
      borderRadius: BorderRadius.circular(8),
    ),
    child: child,
  );
}

class SectionTitle extends StatelessWidget {
  const SectionTitle(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Semantics(
    header: true,
    child: Text(
      text,
      style: const TextStyle(
        fontSize: 13,
        fontWeight: FontWeight.w600,
        letterSpacing: .5,
      ),
    ),
  );
}

class StatusBadge extends StatelessWidget {
  const StatusBadge(this.text, {required this.color, super.key});
  final String text;
  final Color color;

  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
    decoration: BoxDecoration(
      border: Border.all(color: border),
      borderRadius: BorderRadius.circular(4),
    ),
    child: Text(
      text,
      style: TextStyle(
        color: color,
        fontSize: 10,
        fontWeight: FontWeight.w600,
        letterSpacing: .6,
      ),
    ),
  );
}

class Metric extends StatelessWidget {
  const Metric(this.label, this.value, {super.key});
  final String label;
  final String value;

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.start,
    children: [
      Text(label, style: const TextStyle(color: muted, fontSize: 12)),
      const SizedBox(height: 4),
      Text(
        value,
        style: const TextStyle(fontSize: 23, fontWeight: FontWeight.w600),
      ),
    ],
  );
}

class LogoPainter extends CustomPainter {
  const LogoPainter();

  @override
  void paint(Canvas canvas, Size size) {
    canvas.save();
    canvas.scale(size.width / 64, size.height / 64);
    final pen = Paint()
      ..color = cyan
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2
      ..strokeCap = StrokeCap.round;
    canvas.drawLine(const Offset(12, 7), const Offset(52, 7), pen);
    canvas.drawLine(const Offset(12, 57), const Offset(52, 57), pen);
    canvas.drawArc(
      Rect.fromCircle(center: const Offset(32, 32), radius: 18),
      .3,
      5.4,
      false,
      pen,
    );
    canvas.drawArc(
      Rect.fromCircle(center: const Offset(32, 32), radius: 11),
      -1.3,
      1.3,
      false,
      pen,
    );
    canvas.drawLine(const Offset(32, 32), const Offset(43, 21), pen);
    canvas.drawCircle(
      const Offset(32, 32),
      7,
      Paint()..color = cyan.withValues(alpha: .12),
    );
    canvas.drawCircle(const Offset(32, 32), 3, Paint()..color = cyan);
    canvas.restore();
  }

  @override
  bool shouldRepaint(LogoPainter oldDelegate) => false;
}

class RadarScope extends StatefulWidget {
  const RadarScope({
    required this.reading,
    required this.serialMode,
    super.key,
  });
  final Reading? reading;
  final bool serialMode;

  @override
  State<RadarScope> createState() => _RadarScopeState();
}

class _RadarScopeState extends State<RadarScope> with TickerProviderStateMixin {
  late final sweep = AnimationController(
    vsync: this,
    duration: const Duration(seconds: 6),
  );
  late final shock = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 1100),
  );
  late final ripple = AnimationController(
    vsync: this,
    duration: rippleTone(widget.reading).$3,
  );
  late final animation = Listenable.merge([sweep, shock, ripple]);

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _animate();
  }

  @override
  void didUpdateWidget(RadarScope oldWidget) {
    super.didUpdateWidget(oldWidget);
    _animate();
    final reading = widget.reading;
    // Nous déclenchons l’onde uniquement à réception d’une nouvelle mesure de choc.
    if (widget.serialMode &&
        (reading?.piezoShock ?? 0) > 0 &&
        !identical(reading, oldWidget.reading) &&
        !MediaQuery.disableAnimationsOf(context)) {
      shock.forward(from: 0);
    }
  }

  void _animate() {
    if (MediaQuery.disableAnimationsOf(context) ||
        widget.reading == null ||
        widget.reading!.radarLost) {
      sweep.stop();
      shock.stop();
      ripple.stop();
      return;
    }
    if (!sweep.isAnimating) sweep.repeat();
    // Nous accélérons les ondes avec la gravité sans réinitialiser leur phase.
    final period = rippleTone(widget.reading).$3;
    if (ripple.duration != period || !ripple.isAnimating) {
      ripple.duration = period;
      ripple.repeat();
    }
  }

  @override
  void dispose() {
    sweep.dispose();
    shock.dispose();
    ripple.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final reading = widget.reading;
    final gates = reading?.gates;
    final label = reading == null
        ? 'Radar en attente de télémétrie'
        : reading.radarLost
        ? 'Radar sans signal'
        : widget.serialMode
        ? 'Distance radar : ${reading.distance == null ? 'indisponible' : '${reading.distance} centimètres'}. Choc piézo : ${reading.piezoShock ?? 'indisponible'}.'
        : 'Énergie radar par porte : ${List.generate(16, (i) => '$i : ${gates != null && i < gates.length ? gates[i] : 'indisponible'}').join(', ')}';
    return Semantics(
      label: label,
      image: true,
      child: Center(
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 780),
          child: LayoutBuilder(
            // Sur mobile, nous gagnons de la hauteur pour agrandir l’arc.
            builder: (context, constraints) => AspectRatio(
              aspectRatio: constraints.maxWidth < 520 ? 1.6 : 1.85,
              child: RepaintBoundary(
                child: CustomPaint(
                  painter: RadarPainter(
                    reading: reading,
                    serialMode: widget.serialMode,
                    sweep: sweep,
                    shock: shock,
                    ripple: ripple,
                    animated: !MediaQuery.disableAnimationsOf(context),
                    animation: animation,
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class RadarPainter extends CustomPainter {
  RadarPainter({
    required this.reading,
    required this.serialMode,
    required this.sweep,
    required this.shock,
    required this.ripple,
    required this.animated,
    required Listenable animation,
  }) : super(repaint: animation);
  final Reading? reading;
  final bool serialMode;
  final Animation<double> sweep;
  final Animation<double> shock;
  final Animation<double> ripple;
  final bool animated;

  void _label(
    Canvas canvas,
    String text,
    Offset position, {
    Color color = muted,
    double size = 10,
  }) {
    final painter = TextPainter(
      text: TextSpan(
        text: text,
        style: numericStyle.copyWith(color: color, fontSize: size),
      ),
      textDirection: TextDirection.ltr,
    )..layout();
    painter.paint(
      canvas,
      position - Offset(painter.width / 2, painter.height / 2),
    );
    painter.dispose();
  }

  @override
  void paint(Canvas canvas, Size size) {
    final origin = Offset(size.width / 2, size.height - 28);
    final radius = math.min(size.width / 2 - 24, origin.dy - 28);
    if (radius <= 0) return;
    final line = Paint()
      ..color = border
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1;
    Offset polar(double angle, double distance) =>
        origin + Offset(math.cos(angle), math.sin(angle)) * distance;
    final field = Path()
      ..moveTo(origin.dx - radius, origin.dy)
      ..arcTo(
        Rect.fromCircle(center: origin, radius: radius),
        math.pi,
        math.pi,
        false,
      )
      ..close();
    canvas.save();
    canvas.clipPath(field);
    // Nous gardons le grain déterministe et décoratif, sans faux échos.
    final random = math.Random(17);
    for (var i = 0; i < 190; i++) {
      canvas.drawCircle(
        Offset(
          origin.dx - radius + random.nextDouble() * radius * 2,
          origin.dy - random.nextDouble() * radius,
        ),
        .6,
        Paint()..color = ink.withValues(alpha: .045),
      );
    }
    final available = reading != null && !reading!.radarLost;
    final angle = math.pi + sweep.value * math.pi;
    if (available) {
      final beam = Path()
        ..moveTo(origin.dx, origin.dy)
        ..arcTo(
          Rect.fromCircle(center: origin, radius: radius),
          angle - .17,
          .17,
          false,
        )
        ..close();
      canvas.drawPath(beam, Paint()..color = cyan.withValues(alpha: .06));
      canvas.drawLine(
        origin,
        polar(angle, radius),
        Paint()
          ..color = cyan.withValues(alpha: .6)
          ..strokeWidth = 1,
      );
    }
    for (var i = 1; i <= 6; i++) {
      canvas.drawArc(
        Rect.fromCircle(center: origin, radius: radius * i / 6),
        math.pi,
        math.pi,
        false,
        line,
      );
    }
    for (var i = 0; i <= 6; i++) {
      canvas.drawLine(origin, polar(math.pi + math.pi * i / 6, radius), line);
    }
    final (_, tone, _, weight) = rippleTone(reading);
    if (available) {
      // Ondes concentriques (« goutte d’eau ») émises depuis la Sonde : purement
      // radiales, elles ne suggèrent aucune direction.
      const waves = 3;
      for (var k = 0; k < waves; k++) {
        final phase = animated
            ? (ripple.value + k / waves) % 1
            : (k + 1) / (waves + 1);
        final fade = math.pow(1 - phase, 1.4).toDouble();
        canvas.drawCircle(
          origin,
          radius * (.04 + phase * .96),
          Paint()
            ..color = tone.withValues(alpha: .08 + fade * .5)
            ..style = PaintingStyle.stroke
            ..strokeWidth = weight * (.6 + fade * .8),
        );
      }
      canvas.drawCircle(origin, 7, Paint()..color = tone.withValues(alpha: .3));
    }
    if (serialMode && (reading?.piezoShock ?? 0) > 0 && shock.value < 1) {
      canvas.drawCircle(
        origin,
        radius * (.12 + shock.value * .85),
        Paint()
          ..color = tone.withValues(alpha: (1 - shock.value) * .8)
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2.5,
      );
    }
    canvas.restore();
    canvas.drawLine(polar(math.pi, radius), polar(0, radius), line);
    for (var i = 0; i <= 48; i++) {
      final tick = math.pi + math.pi * i / 48;
      canvas.drawLine(
        polar(tick, radius + 3),
        polar(tick, radius + (i % 8 == 0 ? 9 : 5)),
        line,
      );
    }
    for (var i = 0; i <= 6; i++) {
      _label(
        canvas,
        i == 6 ? '6 m' : '$i',
        Offset(origin.dx + radius * i / 6, origin.dy + 14),
      );
    }
    if (!serialMode) {
      final gates = available ? reading?.gates : null;
      final compact = radius < 170;
      for (var i = 0; i < 16; i++) {
        final gateAngle = math.pi + (i + .5) * math.pi / 16;
        final energy = gates != null && i < gates.length ? gates[i] : null;
        final fraction = (energy ?? 0).clamp(0, 65535) / 65535;
        canvas.drawCircle(
          polar(gateAngle, radius * .84),
          (compact ? 2.5 : 3) + fraction * (compact ? 4 : 6),
          Paint()
            ..color = energy == null
                ? border
                : cyan.withValues(alpha: .22 + fraction * .78),
        );
        _label(
          canvas,
          '$i',
          polar(gateAngle, radius * .84 - (compact ? 14 : 19)),
          size: compact ? 9 : 10,
        );
      }
    } else if (available &&
        reading?.distance != null &&
        reading!.distance! >= 0 &&
        reading!.distance! <= 600) {
      // Le LD2420 ne fournit qu’une distance radiale : nous traçons l’arc
      // d’équidistance complet, jamais un point orienté.
      final reach = radius * reading!.distance! / 600;
      final phase = animated ? ripple.value * .96 + .04 : 1.0;
      final impact = math.max(0.0, 1 - (phase * radius - reach).abs() / 28);
      canvas.drawArc(
        Rect.fromCircle(center: origin, radius: reach),
        math.pi,
        math.pi,
        false,
        Paint()
          ..color = tone.withValues(alpha: .25 + impact * .2)
          ..style = PaintingStyle.stroke
          ..strokeWidth = 7 + impact * 5,
      );
      canvas.drawArc(
        Rect.fromCircle(center: origin, radius: reach),
        math.pi,
        math.pi,
        false,
        Paint()
          ..color = tone
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2,
      );
      final tag = Offset(origin.dx, origin.dy - reach - 14);
      canvas.drawRRect(
        RRect.fromRectAndRadius(
          Rect.fromCenter(center: tag, width: 64, height: 20),
          const Radius.circular(4),
        ),
        Paint()..color = panel,
      );
      _label(
        canvas,
        '${(reading!.distance! / 100).toStringAsFixed(2)} m',
        tag,
        color: tone,
        size: 12,
      );
    }
    canvas.drawCircle(origin, 3, Paint()..color = cyan);
    if (!available ||
        (serialMode && reading?.distance == null) ||
        (reading?.distance ?? 0) > 600) {
      final text = reading == null
          ? 'EN ATTENTE'
          : reading!.radarLost
          ? 'RADAR SANS SIGNAL'
          : (reading?.distance ?? 0) > 600
          ? 'DISTANCE > 6 m'
          : 'DISTANCE INDISPONIBLE';
      final center = Offset(origin.dx, origin.dy - radius * .45);
      canvas.drawRect(
        Rect.fromCenter(
          center: center,
          width: math.min(220, size.width - 16),
          height: 28,
        ),
        Paint()..color = panel,
      );
      _label(
        canvas,
        text,
        center,
        color: reading?.radarLost == true ? amber : muted,
        size: 11,
      );
    }
  }

  @override
  bool shouldRepaint(RadarPainter oldDelegate) =>
      reading != oldDelegate.reading ||
      serialMode != oldDelegate.serialMode ||
      sweep != oldDelegate.sweep ||
      shock != oldDelegate.shock ||
      ripple != oldDelegate.ripple ||
      animated != oldDelegate.animated;
}
