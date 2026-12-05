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
  late final animation = Listenable.merge([sweep, shock]);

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
    } else if (!sweep.isAnimating) {
      sweep.repeat();
    }
  }

  @override
  void dispose() {
    sweep.dispose();
    shock.dispose();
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
    required Listenable animation,
  }) : super(repaint: animation);
  final Reading? reading;
  final bool serialMode;
  final Animation<double> sweep;
  final Animation<double> shock;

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
    if (serialMode && (reading?.piezoShock ?? 0) > 0 && shock.value < 1) {
      canvas.drawCircle(
        origin,
        radius * (.12 + shock.value * .85),
        Paint()
          ..color = amber.withValues(alpha: (1 - shock.value) * .7)
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1.5,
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
      // Nous utilisons un axe fixe car le radar ne fournit aucun azimut.
      final point = polar(-math.pi / 2, radius * reading!.distance! / 600);
      final reticle = Paint()
        ..color = cyan
        ..style = PaintingStyle.stroke
        ..strokeWidth = 1;
      canvas.drawCircle(point, 7, reticle);
      canvas.drawLine(
        point - const Offset(12, 0),
        point + const Offset(12, 0),
        reticle,
      );
      canvas.drawLine(
        point - const Offset(0, 12),
        point + const Offset(0, 12),
        reticle,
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
      shock != oldDelegate.shock;
}
