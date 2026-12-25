import 'dart:async';
import 'dart:math' as math;
import 'dart:ui' as ui show Picture, PictureRecorder;

import 'package:flutter/foundation.dart' show listEquals;
import 'package:flutter/material.dart';

import 'alert_frame.dart' show alertFlagPiezoShock;
import 'display_state.dart';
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
    chipTheme: ChipThemeData(
      backgroundColor: background,
      selectedColor: cyan.withValues(alpha: .16),
      checkmarkColor: cyan,
      side: const BorderSide(color: border),
      labelStyle: TextStyle(
        fontFamily: 'NotoSans',
        color: WidgetStateColor.resolveWith(
          (states) => states.contains(WidgetState.selected) ? cyan : ink,
        ),
      ),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        side: const BorderSide(color: border),
        minimumSize: const Size(48, 48),
      ),
    ),
  );
}

/// Libellé, couleur et icône d’un verdict. Le rouge reste réservé à l’alerte
/// confirmée ; l’ambre couvre l’indice et toute mesure qui ne permet pas de
/// conclure ; le vert exige une Sonde qui mesure.
(String, Color, IconData) verdictStyle(Verdict verdict) => switch (verdict) {
  Verdict.alert => ('Alerte confirmée', alertRed, Icons.error_outline),
  Verdict.hint => ('Indice à vérifier', amber, Icons.warning_amber_rounded),
  Verdict.radarLost => ('Radar sans signal', amber, Icons.sensors_off),
  Verdict.moving => ('Posez la Sonde', amber, Icons.vibration),
  Verdict.clear => ('Rien détecté', emerald, Icons.sensors),
  Verdict.waiting => ('Mesure en cours', muted, Icons.sensors_outlined),
};

/// Ondes du scope, accordées au verdict lissé : couleur, période de propagation
/// et épaisseur. Gris quand la Sonde ne peut pas conclure.
(Color, Duration, double) rippleTone(Verdict verdict) => switch (verdict) {
  Verdict.alert => (alertRed, const Duration(milliseconds: 1200), 2.4),
  Verdict.hint => (amber, const Duration(milliseconds: 2000), 1.8),
  Verdict.clear => (emerald, const Duration(milliseconds: 3200), 1.2),
  _ => (muted, const Duration(milliseconds: 3200), 1.2),
};

/// Distance déjà arrondie au demi-mètre : « 1 m », « 1,5 m ».
String halfMetres(int cm) => '${decimal(cm / 100, cm % 100 == 0 ? 0 : 1)} m';

/// Nombre décimal à la française (virgule), affiché en chiffres tabulaires.
String decimal(num value, int digits) =>
    value.toStringAsFixed(digits).replaceAll('.', ',');

String _two(int value) => value.toString().padLeft(2, '0');

/// Heure locale : « 09:32:10 ».
String clockTime(DateTime time) {
  final local = time.toLocal();
  return '${_two(local.hour)}:${_two(local.minute)}:${_two(local.second)}';
}

/// Date et heure locales : « 24/12/2026 · 09:32:10 ».
String formatTimestamp(DateTime time) {
  final local = time.toLocal();
  return '${_two(local.day)}/${_two(local.month)}/${local.year} · ${clockTime(time)}';
}

/// Heure seule le jour même, précédée du jour sinon : « 23/12 09:32:10 ».
String momentText(DateTime time, DateTime now) {
  final at = time.toLocal();
  final today = now.toLocal();
  final sameDay =
      at.year == today.year && at.month == today.month && at.day == today.day;
  return sameDay
      ? clockTime(time)
      : '${_two(at.day)}/${_two(at.month)} ${clockTime(time)}';
}

/// Durée lisible : « 12 s », « 3 min 5 s », « 1 h 2 min ».
String durationText(Duration duration) {
  final seconds = duration.inSeconds;
  if (seconds < 60) return '$seconds s';
  if (seconds < 3600) return '${seconds ~/ 60} min ${seconds % 60} s';
  return '${seconds ~/ 3600} h ${seconds % 3600 ~/ 60} min';
}

/// Couches du scope pour une lecture et sa décision lissée. Le LD2420 ne mesure
/// qu’une distance radiale : aucune couche ne place une cible à gauche ou à
/// droite.
@immutable
class ScopeLayers {
  const ScopeLayers._({
    required this.ripples,
    required this.sweep,
    required this.arc,
    required this.rawEcho,
  });

  factory ScopeLayers.of(Reading? reading, Decision decision) {
    final signal = reading != null && !reading.radarLost;
    final distance = signal ? decision.distanceCm : null;
    final arc = distance != null && distance <= rangeCm;
    return ScopeLayers._(
      ripples: signal,
      sweep: distance != null,
      arc: arc,
      rawEcho:
          arc &&
          decision.verdict != Verdict.alert &&
          decision.verdict != Verdict.hint,
    );
  }

  /// Échelle du scope : 0–6 m.
  static const rangeCm = 600;

  /// Ondes concentriques de gravité, émises depuis la Sonde (Démo et Série).
  final bool ripples;

  /// Faisceau de lecture : uniquement avec une distance reçue.
  final bool sweep;

  /// Arc d’équidistance complet : distance reçue dans l’échelle 0–6 m.
  final bool arc;

  /// Distance sans alerte ni indice : arc atténué, écho non confirmé.
  final bool rawEcho;
}

/// Surveillance de la liaison Série, calculée côté interface sans toucher au
/// flux : âge de la dernière trame, silence au-delà de [staleAfter], trames
/// manquantes déduites des trous de `seq` (radio LoRa ou file de la Sonde),
/// décision lissée à afficher et dernière lecture reçue.
class LinkMonitor extends ChangeNotifier {
  LinkMonitor({DateTime Function()? clock}) : _clock = clock ?? DateTime.now;

  static const staleAfter = DecisionSmoother.silence;
  static const _seqModulo = 0x10000;
  static const _maxGap = 1000; // au-delà : Sonde redémarrée ou trame étrangère
  static const _minFramesForLoss = 10;

  final DateTime Function() _clock;
  final _smoother = DecisionSmoother();
  Timer? _ticker;
  Reading? _reading;
  DateTime? _lastAt;
  int? _lastSeq;
  int _received = 0;
  int _missing = 0;
  bool _live = false;
  Object? _source;
  Reading? _lastReading;
  DateTime? _lastReadingAt;

  bool get live => _live;

  /// Dernière lecture reçue de la source affichée, et son heure. Elles
  /// survivent à une coupure, jamais à un changement de source : ce sont des
  /// valeurs passées, à dater à l’écran.
  Reading? get lastReading => _lastReading;
  DateTime? get lastReadingAt => _lastReadingAt;

  DateTime get now => _clock();

  /// Âge de la dernière trame reçue, ou `null` sans trame.
  Duration? get age => _lastAt == null ? null : _clock().difference(_lastAt!);

  /// Liaison active mais muette : l’état affiché n’est plus actuel.
  bool get stale => _live && _lastAt != null && age! >= staleAfter;

  /// Décision lissée ; [Verdict.waiting] sans Trame récente.
  Decision get decision => _smoother.at(_clock());

  /// Part de trames manquantes (en %), dès [_minFramesForLoss] trames attendues.
  double? get lossPct {
    final expected = _received + _missing;
    return !_live || expected < _minFramesForLoss
        ? null
        : 100 * _missing / expected;
  }

  /// Nous observons chaque mise à jour du flux ; âge et pertes ne concernent
  /// qu’une liaison réelle. [source] identifie la source affichée.
  void update(Reading? reading, {required bool live, Object? source}) {
    if (source != _source) {
      _source = source;
      _lastReading = null;
      _lastReadingAt = null;
    }
    if (live != _live) {
      _live = live;
      _reset();
    }
    if (!identical(reading, _reading)) {
      _reading = reading;
      reading == null ? _smoother.reset() : _add(reading);
    }
    // Les âges affichés avancent chaque seconde, même pendant une coupure.
    if (live || _lastReading != null) {
      _ticker ??= Timer.periodic(
        const Duration(seconds: 1),
        (_) => notifyListeners(),
      );
    } else {
      _ticker?.cancel();
      _ticker = null;
    }
  }

  void _add(Reading reading) {
    final now = _clock();
    _smoother.add(reading, now);
    _lastReading = reading;
    _lastReadingAt = now;
    if (!_live) return;
    _lastAt = now;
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
    _smoother.reset();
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

/// Voyant de liaison : une onde part à chaque nouvelle Trame reçue.
class PulseDot extends StatefulWidget {
  const PulseDot({
    required this.color,
    required this.reading,
    required this.live,
    super.key,
  });
  final Color color;
  final Reading? reading;

  /// Liaison ouverte et vivante ; le voyant reste fixe sinon.
  final bool live;

  @override
  State<PulseDot> createState() => _PulseDotState();
}

class _PulseDotState extends State<PulseDot>
    with SingleTickerProviderStateMixin {
  late final AnimationController pulse;

  @override
  void initState() {
    super.initState();
    pulse = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 900),
      value: 1,
    );
  }

  @override
  void didUpdateWidget(PulseDot oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (widget.live &&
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
  Widget build(BuildContext context) => SizedBox.square(
    dimension: 14,
    child: RepaintBoundary(
      child: CustomPaint(
        painter: _PulsePainter(
          color: widget.color,
          pulse: widget.live ? pulse : null,
        ),
      ),
    ),
  );
}

/// Pastille de connexion : voyant pulsant à chaque nouvelle trame, âge de la
/// dernière trame et trames manquantes, d’après le [LinkMonitor] partagé.
class LiveBadge extends StatelessWidget {
  const LiveBadge({
    required this.label,
    required this.reading,
    required this.link,
    this.fault,
    super.key,
  });
  final String label;
  final Reading? reading;
  final LinkMonitor link;

  /// Liaison coupée : remplace l’âge de la dernière trame.
  final String? fault;

  @override
  Widget build(BuildContext context) {
    final live = link.live && fault == null;
    final age = link.age;
    final stale = fault != null || age == null || link.stale;
    final loss = link.lossPct;
    final dot = !live && fault == null ? muted : (stale ? amber : emerald);
    final lossText = loss == null
        ? ''
        : ' · pertes ${loss.toStringAsFixed(0)} %';
    final status = !live
        ? fault
        : age == null
        ? 'LIVE · en attente'
        : '${stale ? 'SILENCE' : 'LIVE'} · ${durationText(age)}$lossText';
    return Semantics(
      label: !live
          ? (fault == null ? label : '$label, liaison coupée')
          : '$label, ${stale ? 'aucune trame récente' : 'connectée'}, dernière trame il y a ${age?.inSeconds ?? '—'} secondes'
                '${loss == null ? '' : ', ${loss.toStringAsFixed(0)} % de trames manquantes'}',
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
            PulseDot(color: dot, reading: reading, live: live && !stale),
            const SizedBox(width: 8),
            Flexible(
              child: Text(
                label,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: const TextStyle(
                  color: cyan,
                  fontSize: 10,
                  fontWeight: FontWeight.w600,
                  letterSpacing: .6,
                ),
              ),
            ),
            if (status != null) ...[
              const SizedBox(width: 8),
              Flexible(
                child: Text(
                  status,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    color: stale ? amber : emerald,
                    fontSize: 10,
                    fontWeight: FontWeight.w700,
                    letterSpacing: .6,
                  ),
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
  _PulsePainter({required this.color, required this.pulse})
    : super(repaint: pulse);

  final Color color;
  final Animation<double>? pulse;
  final Paint _paint = Paint();

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    final progress = pulse?.value ?? 1.0;
    if (progress < 1) {
      canvas.drawCircle(
        center,
        3 + progress * 4,
        _paint..color = color.withValues(alpha: (1 - progress) * .55),
      );
    }
    canvas.drawCircle(center, 3.5, _paint..color = color);
  }

  @override
  bool shouldRepaint(_PulsePainter oldDelegate) =>
      color != oldDelegate.color || pulse != oldDelegate.pulse;
}

/// Statut IMU compact : ambre maintenu ~2 s après un mouvement de la Sonde
/// (`flags & 0x01` à 0), pour que le filtrage reste lisible entre deux trames.
class ImuIndicator extends StatefulWidget {
  const ImuIndicator({required this.reading, this.stale = false, super.key});
  final Reading? reading;

  /// Liaison muette ou coupée : l’état IMU reçu n’est plus actuel.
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
        ? ('IMU · inconnue', muted, Icons.sensors_off_outlined)
        : imu == false || _held
        ? ('IMU · Posez la Sonde', amber, Icons.vibration)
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
            Flexible(
              child: Text(
                text,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(
                  color: color,
                  fontSize: 10,
                  fontWeight: FontWeight.w600,
                  letterSpacing: .6,
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class Surface extends StatelessWidget {
  const Surface({
    required this.child,
    this.edge,
    this.padding = const EdgeInsets.all(18),
    super.key,
  });
  final Widget child;
  final Color? edge;
  final EdgeInsets padding;

  @override
  Widget build(BuildContext context) => Container(
    padding: padding,
    decoration: BoxDecoration(
      color: panel,
      border: Border.all(color: edge ?? border),
      borderRadius: BorderRadius.circular(8),
    ),
    child: child,
  );
}

/// Texte sur une seule ligne, réduit plutôt que replié s’il est trop large,
/// sans changer la hauteur occupée : rien ne se déplace quand il change.
class FitLine extends StatelessWidget {
  const FitLine(this.text, {required this.style, this.suffix, super.key});
  final String text;
  final TextStyle style;

  /// Précision ajoutée à la suite, en gris.
  final String? suffix;

  @override
  Widget build(BuildContext context) => Stack(
    alignment: Alignment.centerLeft,
    children: [
      ExcludeSemantics(child: Text(' ', style: style)),
      FittedBox(
        fit: BoxFit.scaleDown,
        alignment: Alignment.centerLeft,
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Text(text, style: style),
            if (suffix case final suffix?)
              Text(
                suffix,
                style: style.copyWith(
                  color: muted,
                  fontWeight: FontWeight.w400,
                ),
              ),
          ],
        ),
      ),
    ],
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

/// Invitation à ouvrir un panneau (« Historique (12) › »). La zone tactile est
/// celle de la carte qui la contient.
class PanelLink extends StatelessWidget {
  const PanelLink(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      Text(
        text,
        style: const TextStyle(
          color: cyan,
          fontSize: 12,
          fontWeight: FontWeight.w600,
        ),
      ),
      const Icon(Icons.chevron_right, color: cyan, size: 16),
    ],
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
      maxLines: 1,
      overflow: TextOverflow.ellipsis,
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
  const Metric(this.label, this.value, {this.color, super.key});
  final String label;
  final String value;
  final Color? color;

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.start,
    children: [
      Text(label, style: const TextStyle(color: muted, fontSize: 12)),
      const SizedBox(height: 4),
      Text(
        value,
        style: TextStyle(
          color: color,
          fontSize: 23,
          fontWeight: FontWeight.w600,
        ),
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

/// Vrai choc piézo : seul le bit `flags & 0x08` de la Sonde fait foi.
bool _realShock(Reading? reading) =>
    ((reading?.flags ?? 0) & alertFlagPiezoShock) != 0;

class RadarScope extends StatefulWidget {
  const RadarScope({
    required this.reading,
    required this.decision,
    required this.serialMode,
    super.key,
  });
  final Reading? reading;

  /// Décision lissée : couleur des ondes et distance au demi-mètre.
  final Decision decision;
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
    duration: rippleTone(widget.decision.verdict).$2,
  );
  late final animation = Listenable.merge([sweep, shock, ripple]);
  final _RadarResources _resources = _RadarResources();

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
    if (identical(reading, oldWidget.reading)) return;
    // Nous déclenchons l’onde uniquement à réception d’une nouvelle mesure de choc.
    if (widget.serialMode &&
        _realShock(reading) &&
        !MediaQuery.disableAnimationsOf(context)) {
      shock.forward(from: 0);
    }
  }

  void _animate() {
    final still = MediaQuery.disableAnimationsOf(context);
    final layers = ScopeLayers.of(widget.reading, widget.decision);
    // Distance inconnue : le faisceau s’arrête, rien n’est mesuré.
    if (still || !layers.sweep) {
      sweep.stop();
    } else if (!sweep.isAnimating) {
      sweep.repeat();
    }
    if (still || !layers.ripples) {
      ripple.stop();
    } else {
      // Nous accélérons les ondes avec la gravité sans réinitialiser leur phase.
      final period = rippleTone(widget.decision.verdict).$2;
      if (ripple.duration != period || !ripple.isAnimating) {
        ripple.duration = period;
        ripple.repeat();
      }
    }
    // Le piézo est un capteur distinct : son onde de choc survit à la perte
    // du radar, sauf animations réduites.
    if (still) shock.stop();
  }

  @override
  void dispose() {
    sweep.dispose();
    shock.dispose();
    ripple.dispose();
    _resources.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final reading = widget.reading;
    final distance = widget.decision.distanceCm;
    final label = [
      if (reading == null)
        'Radar : aucune mesure'
      else if (reading.radarLost)
        'Radar sans signal'
      else if (distance == null)
        'Distance radar indisponible'
      else
        'Distance radar : environ ${halfMetres(distance)}, aucune direction mesurée',
      if (widget.serialMode && reading != null)
        'Choc piézo : ${reading.piezoShock ?? 'indisponible'}',
    ].join('. ');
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
                  painter: _RadarPainter(
                    resources: _resources,
                    reading: reading,
                    decision: widget.decision,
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

/// Les trois dessins fixes gardent leur ordre autour des animations.
class _RadarGrid {
  _RadarGrid(this.size)
    : origin = Offset(size.width / 2, size.height - 28),
      radius = math.min(size.width / 2 - 24, size.height - 56);

  final Size size;
  final Offset origin;
  final double radius;
  late final Rect rim = Rect.fromCircle(center: origin, radius: radius);
  late final Path field = Path()
    ..moveTo(origin.dx - radius, origin.dy)
    ..arcTo(rim, math.pi, math.pi, false)
    ..close();

  ui.Picture? _grain;
  ui.Picture? _lines;
  ui.Picture? _scale;

  Offset polar(double angle, double distance) =>
      origin + Offset(math.cos(angle), math.sin(angle)) * distance;

  static ui.Picture _record(void Function(Canvas) draw) {
    final recorder = ui.PictureRecorder();
    draw(Canvas(recorder));
    return recorder.endRecording();
  }

  ui.Picture get grain => _grain ??= _record((canvas) {
    // Grain déterministe et décoratif, sans faux échos.
    final random = math.Random(17);
    final paint = Paint()..color = ink.withValues(alpha: .045);
    for (var i = 0; i < 190; i++) {
      canvas.drawCircle(
        Offset(
          origin.dx - radius + random.nextDouble() * radius * 2,
          origin.dy - random.nextDouble() * radius,
        ),
        .6,
        paint,
      );
    }
  });

  ui.Picture get lines => _lines ??= _record((canvas) {
    final line = Paint()
      ..color = border
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1;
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
  });

  ui.Picture get scale => _scale ??= _record((canvas) {
    final line = Paint()
      ..color = border
      ..strokeWidth = 1;
    canvas.drawLine(polar(math.pi, radius), polar(0, radius), line);
    for (var i = 0; i <= 48; i++) {
      final tick = math.pi + math.pi * i / 48;
      canvas.drawLine(
        polar(tick, radius + 3),
        polar(tick, radius + (i % 8 == 0 ? 9 : 5)),
        line,
      );
    }
    final label = TextPainter(textDirection: TextDirection.ltr);
    for (var i = 0; i <= 6; i++) {
      label.text = TextSpan(
        text: i == 6 ? '6 m' : '$i',
        style: numericStyle.copyWith(color: muted, fontSize: 10),
      );
      label.layout();
      _paintCenteredLabel(
        canvas,
        label,
        Offset(origin.dx + radius * i / 6, origin.dy + 14),
      );
    }
    label.dispose();
  });

  void dispose() {
    _grain?.dispose();
    _lines?.dispose();
    _scale?.dispose();
  }
}

void _paintCenteredLabel(Canvas canvas, TextPainter label, Offset position) {
  label.paint(canvas, position - Offset(label.width / 2, label.height / 2));
}

/// Ressources réutilisées par les peintres successifs d’un même scope.
class _RadarResources {
  _RadarGrid? _grid;
  final fill = Paint();
  final stroke = Paint()..style = PaintingStyle.stroke;
  final beam = Path();
  final _label = TextPainter(textDirection: TextDirection.ltr);
  (String, Color, double)? _labelStyle;

  _RadarGrid grid(Size size) {
    final current = _grid;
    if (current != null && current.size == size) return current;
    current?.dispose();
    return _grid = _RadarGrid(size);
  }

  void label(
    Canvas canvas,
    String text,
    Offset position,
    Color color,
    double size,
  ) {
    final style = (text, color, size);
    if (style != _labelStyle) {
      _label.text = TextSpan(
        text: text,
        style: numericStyle.copyWith(color: color, fontSize: size),
      );
      _label.layout();
      _labelStyle = style;
    }
    _paintCenteredLabel(canvas, _label, position);
  }

  void dispose() {
    _grid?.dispose();
    _label.dispose();
  }
}

class _RadarPainter extends CustomPainter {
  _RadarPainter({
    required this.resources,
    required Reading? reading,
    required Decision decision,
    required bool serialMode,
    required this.sweep,
    required this.shock,
    required this.ripple,
    required this.animated,
    required Listenable animation,
  }) : distance = decision.distanceCm,
       lost = reading?.radarLost == true,
       waiting = reading == null,
       layers = ScopeLayers.of(reading, decision),
       tone = rippleTone(decision.verdict).$1,
       weight = rippleTone(decision.verdict).$3,
       hasShock = serialMode && _realShock(reading),
       super(repaint: animated ? animation : null);

  final _RadarResources resources;
  final int? distance;
  final bool lost;
  final bool waiting;
  final ScopeLayers layers;
  final Color tone;
  final double weight;
  final bool hasShock;
  final Animation<double> sweep;
  final Animation<double> shock;
  final Animation<double> ripple;
  final bool animated;

  static final _beamFill = cyan.withValues(alpha: .06);
  static final _beamLine = cyan.withValues(alpha: .6);

  @override
  void paint(Canvas canvas, Size size) {
    final grid = resources.grid(size);
    final origin = grid.origin;
    final radius = grid.radius;
    if (radius <= 0) return;
    final fill = resources.fill;
    final stroke = resources.stroke;

    canvas.save();
    canvas.clipPath(grid.field);
    canvas.drawPicture(grid.grain);
    // Le faisceau anime la lecture d’une distance reçue.
    if (animated && layers.sweep) {
      final angle = math.pi + sweep.value * math.pi;
      final beam = resources.beam
        ..reset()
        ..moveTo(origin.dx, origin.dy)
        ..arcTo(grid.rim, angle - .17, .17, false)
        ..close();
      canvas.drawPath(beam, fill..color = _beamFill);
      canvas.drawLine(
        origin,
        grid.polar(angle, radius),
        stroke
          ..color = _beamLine
          ..strokeWidth = 1,
      );
    }
    canvas.drawPicture(grid.lines);
    if (layers.ripples) {
      const waves = 3;
      for (var k = 0; k < waves; k++) {
        final phase = animated
            ? (ripple.value + k / waves) % 1
            : (k + 1) / (waves + 1);
        final fade = math.pow(1 - phase, 1.4).toDouble();
        canvas.drawCircle(
          origin,
          radius * (.04 + phase * .96),
          stroke
            ..color = tone.withValues(alpha: .08 + fade * .5)
            ..strokeWidth = weight * (.6 + fade * .8),
        );
      }
      canvas.drawCircle(origin, 7, fill..color = tone.withValues(alpha: .3));
    }
    if (hasShock && shock.value < 1) {
      canvas.drawCircle(
        origin,
        radius * (.12 + shock.value * .85),
        stroke
          // Un choc n’est jamais vert : ambre tant qu’il n’est pas confirmé.
          ..color = (tone == alertRed ? alertRed : amber).withValues(
            alpha: (1 - shock.value) * .8,
          )
          ..strokeWidth = 2.5,
      );
    }
    canvas.restore();
    canvas.drawPicture(grid.scale);

    final distance = this.distance;
    if (layers.arc && distance != null) {
      // L’arc complet représente la seule mesure du LD2420, la distance radiale.
      final reach = radius * distance / ScopeLayers.rangeCm;
      final ring = Rect.fromCircle(center: origin, radius: reach);
      final phase = animated ? ripple.value * .96 + .04 : 1.0;
      final impact = math.max(0.0, 1 - (phase * radius - reach).abs() / 28);
      // Écho non confirmé : arc atténué, sans halo d’impact.
      final dim = layers.rawEcho;
      final arcTone = dim ? muted : tone;
      if (!dim) {
        canvas.drawArc(
          ring,
          math.pi,
          math.pi,
          false,
          stroke
            ..color = tone.withValues(alpha: .25 + impact * .2)
            ..strokeWidth = 7 + impact * 5,
        );
      }
      canvas.drawArc(
        ring,
        math.pi,
        math.pi,
        false,
        stroke
          ..color = arcTone.withValues(alpha: dim ? .45 : 1)
          ..strokeWidth = dim ? 1.5 : 2,
      );
      final tag = Offset(origin.dx, origin.dy - reach - 14);
      canvas.drawRRect(
        RRect.fromRectAndRadius(
          Rect.fromCenter(center: tag, width: 64, height: 20),
          const Radius.circular(4),
        ),
        fill..color = panel,
      );
      resources.label(canvas, distanceLabel!, tag, arcTone, 12);
    }
    canvas.drawCircle(origin, 3, fill..color = cyan);
    if (!layers.arc) {
      final text = waiting
          ? 'AUCUNE MESURE'
          : lost
          ? 'RADAR SANS SIGNAL'
          : distance != null && distance > ScopeLayers.rangeCm
          ? 'DISTANCE > 6 m'
          : 'DISTANCE INDISPONIBLE';
      final center = Offset(origin.dx, origin.dy - radius * .45);
      canvas.drawRect(
        Rect.fromCenter(
          center: center,
          width: math.min(220, size.width - 16),
          height: 28,
        ),
        fill..color = panel,
      );
      resources.label(canvas, text, center, lost ? amber : muted, 11);
    }
  }

  late final String? distanceLabel = distance == null
      ? null
      : '~${halfMetres(distance!)}';

  @override
  bool shouldRepaint(_RadarPainter oldDelegate) =>
      distance != oldDelegate.distance ||
      layers.rawEcho != oldDelegate.layers.rawEcho ||
      lost != oldDelegate.lost ||
      waiting != oldDelegate.waiting ||
      tone != oldDelegate.tone ||
      weight != oldDelegate.weight ||
      hasShock != oldDelegate.hasShock ||
      animated != oldDelegate.animated;
}

/// Profil d’énergie brute du LD2420 par porte de distance, de la plus proche
/// (0) à la plus lointaine (15). Les barres suivent l’axe radial de la Sonde :
/// aucune direction n’est représentée.
class GateProfile extends StatelessWidget {
  const GateProfile({required this.gates, super.key});

  /// Énergies 0–65 535, ou `null` en attente de télémétrie.
  final List<int>? gates;

  static const count = 16;
  static const maxEnergy = 65535;

  @override
  Widget build(BuildContext context) {
    final source = gates;
    final values = [
      for (var i = 0; i < count; i++)
        source != null && i < source.length
            ? source[i].clamp(0, maxEnergy)
            : null,
    ];
    const caption = TextStyle(color: muted, fontSize: 10, letterSpacing: .4);
    return Semantics(
      label:
          'Énergie radar par porte, de la plus proche à la plus lointaine : '
          '${[for (var i = 0; i < count; i++) '$i : ${values[i] ?? 'indisponible'}'].join(', ')}',
      excludeSemantics: true,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const Text('ÉNERGIE BRUTE PAR PORTE · 0–65 535', style: caption),
          const SizedBox(height: 8),
          SizedBox(
            height: 40,
            child: CustomPaint(painter: _GatePainter(values)),
          ),
          const SizedBox(height: 6),
          const Row(
            children: [
              Flexible(child: Text('0 · proche', style: caption)),
              Spacer(),
              Flexible(
                child: Text(
                  '15 · lointaine',
                  style: caption,
                  textAlign: TextAlign.end,
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }
}

class _GatePainter extends CustomPainter {
  const _GatePainter(this.values);
  final List<int?> values;

  @override
  void paint(Canvas canvas, Size size) {
    const gap = 3.0;
    final width = (size.width - gap * (values.length - 1)) / values.length;
    if (width <= 0) return;
    for (var i = 0; i < values.length; i++) {
      final energy = values[i];
      final fraction = (energy ?? 0) / GateProfile.maxEnergy;
      final height = math.max(2.0, fraction * size.height);
      final left = i * (width + gap);
      canvas.drawRRect(
        RRect.fromRectAndRadius(
          Rect.fromLTWH(left, size.height - height, width, height),
          const Radius.circular(2),
        ),
        Paint()
          ..color = energy == null
              ? border
              : cyan.withValues(alpha: .3 + fraction * .7),
      );
    }
  }

  @override
  bool shouldRepaint(_GatePainter oldDelegate) =>
      !listEquals(values, oldDelegate.values);
}

/// Analyse temporelle de la Station en Série (`type: "assessment"`) : rythme
/// des frappes, tendance de distance et part de présence confirmée sur la
/// fenêtre glissante. Des indicateurs à vérifier sur le terrain, jamais une
/// certitude.
class AssessmentSummary extends StatelessWidget {
  const AssessmentSummary({required this.assessment, super.key});
  final Assessment assessment;

  /// Pente signée, avec le vrai signe moins typographique (U+2212).
  static String _signed(double value) {
    final sign = value > 0 ? '+' : (value < 0 ? '−' : '');
    return '$sign${decimal(value.abs(), 1)}';
  }

  @override
  Widget build(BuildContext context) {
    final a = assessment;
    final knocks = a.knockEpisodes;
    final period = a.knockPeriodS;
    final (knock, knockColor) = a.knockRegular && period != null
        ? ('Régulières · ~${decimal(period, 1)} s', amber)
        : knocks == 0
        ? ('Aucune', muted)
        : (
            '$knocks frappe${knocks > 1 ? 's' : ''} · '
                'rythme ${knocks < 3 ? 'non établi' : 'irrégulier'}',
            ink,
          );
    final slope = a.distSlope;
    final trend = switch (a.distTrend) {
      'rapprochement' => 'Rapprochement',
      'éloignement' => 'Éloignement',
      'stable' => 'Stable',
      _ => null,
    };
    final distance = trend == null || slope == null
        ? 'Inconnue'
        : '$trend · ${_signed(slope)} cm/s';
    const label = TextStyle(color: muted, fontSize: 12);
    TableRow row(String name, String value, Color color) => TableRow(
      children: [
        Padding(
          padding: const EdgeInsets.only(right: 12, bottom: 6),
          child: Text(name, style: label),
        ),
        Padding(
          padding: const EdgeInsets.only(bottom: 6),
          child: Text(
            value,
            style: TextStyle(
              color: color,
              fontSize: 13,
              fontWeight: FontWeight.w600,
            ),
          ),
        ),
      ],
    );

    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        border: Border.all(color: border),
        borderRadius: BorderRadius.circular(6),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Text(
            'ANALYSE TEMPORELLE · ${a.windowS} S · STATION',
            style: const TextStyle(
              color: muted,
              fontSize: 10,
              fontWeight: FontWeight.w600,
              letterSpacing: .6,
            ),
          ),
          const SizedBox(height: 10),
          Table(
            columnWidths: const {
              0: IntrinsicColumnWidth(),
              1: FlexColumnWidth(),
            },
            defaultVerticalAlignment: TableCellVerticalAlignment.baseline,
            textBaseline: TextBaseline.alphabetic,
            children: [
              if (a.lastAgeS < LinkMonitor.staleAfter.inSeconds &&
                  a.bleCount != null &&
                  a.blePeak != null)
                row('Appareils BLE', '${a.bleCount} · pic ${a.blePeak}', ink),
              row('Frappes', knock, knockColor),
              row(
                'Tendance distance',
                distance,
                trend == null || slope == null ? muted : ink,
              ),
              row('Présence confirmée', '${a.confirmedPct} % du temps', ink),
            ],
          ),
          Text(
            'Sonde en mouvement ${a.imuMovingPct} % · trames manquantes '
            '${decimal(a.lossPct, 1)} %',
            style: const TextStyle(color: muted, fontSize: 11),
          ),
        ],
      ),
    );
  }
}
