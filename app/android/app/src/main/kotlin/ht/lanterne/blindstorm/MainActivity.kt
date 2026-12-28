package ht.lanterne.blindstorm

import android.media.AudioAttributes
import android.media.MediaPlayer
import android.os.Bundle
import android.view.WindowManager
import io.flutter.FlutterInjector
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.MethodChannel
import java.io.File
import java.io.IOException

/**
 * Lecture locale des quatre MP3 créoles embarqués (canal `blindstorm/voice`),
 * pilotée par le même bouton « Activer / Couper le son » que la Station Web,
 * et écran maintenu allumé tant que l'application est affichée.
 * Aucune permission ni dépendance supplémentaire.
 */
class MainActivity : FlutterActivity() {
    private var player: MediaPlayer? = null
    private var channel: MethodChannel? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        channel = MethodChannel(flutterEngine.dartExecutor.binaryMessenger, "blindstorm/voice").apply {
            setMethodCallHandler { call, result ->
                when (call.method) {
                    "play" -> {
                        val asset = call.argument<String>("asset")
                        val rate = call.argument<Double>("rate") ?: 1.0
                        if (asset == null) {
                            result.error("asset", "Annonce absente", null)
                        } else {
                            try {
                                play(asset, rate.toFloat())
                                result.success(null)
                            } catch (error: Exception) {
                                releasePlayer()
                                result.error("play", error.message, null)
                            }
                        }
                    }
                    "stop" -> {
                        releasePlayer()
                        result.success(null)
                    }
                    else -> result.notImplemented()
                }
            }
        }
    }

    @Throws(IOException::class)
    private fun play(asset: String, rate: Float) {
        releasePlayer()
        val key = FlutterInjector.instance().flutterLoader().getLookupKeyForAsset(asset)
        val media = MediaPlayer()
        player = media
        media.setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build(),
        )
        try {
            assets.openFd(key).use { fd ->
                media.setDataSource(fd.fileDescriptor, fd.startOffset, fd.length)
            }
        } catch (compressed: IOException) {
            // Asset compressé dans l'APK : copie unique dans le cache.
            val copy = File(cacheDir, key.replace('/', '_'))
            if (!copy.exists()) {
                assets.open(key).use { input -> copy.outputStream().use { input.copyTo(it) } }
            }
            media.setDataSource(copy.path)
        }
        media.setOnCompletionListener {
            releasePlayer()
            channel?.invokeMethod("ended", null)
        }
        media.prepare()
        media.playbackParams = media.playbackParams.setSpeed(rate)
        media.start()
    }

    private fun releasePlayer() {
        player?.let {
            it.setOnCompletionListener(null)
            try {
                it.stop()
            } catch (_: IllegalStateException) {
                // Lecteur jamais démarré.
            }
            it.release()
        }
        player = null
    }

    override fun onDestroy() {
        releasePlayer()
        channel?.setMethodCallHandler(null)
        super.onDestroy()
    }
}
