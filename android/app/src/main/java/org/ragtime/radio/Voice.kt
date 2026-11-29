package org.ragtime.radio

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.media.audiofx.NoiseSuppressor
import android.os.Handler
import android.os.Looper

/**
 * Voice messages (docs/ANDROID.md, "Voice"). A clip goes on the air as a
 * .sot file (file kind 0x03), sotto's frames; libsotto is a library of its
 * own in the APK, which core's voice::Sotto opens at run time
 * (NativeCore.decodeVoice and encodeVoice). Sound here is 16 kHz mono both
 * ways, as on the desktop.
 */
internal object VoiceRates {
    /** The deck's Rate: codec numbers, fastest first, and what each is called. */
    val ALL = listOf(2 to "2400", 3 to "1200", 4 to "600", 5 to "400")
    fun label(codec: Int) = ALL.firstOrNull { it.first == codec }?.second ?: "2400"
    /** "0:07", "1:30". */
    fun clock(seconds: Double): String { val s = seconds.toInt(); return "%d:%02d".format(s / 60, s % 60) }
}

/** A clip being recorded or made ready to send (VoiceSheet), or none. */
internal data class VoiceDraft(val target: String, val station: String, val codec: Int = 2,
    val recording: Boolean = false, val seconds: Double = 0.0, val bytes: Int = 0,
    val busy: Boolean = false, val error: String = "", val ready: Boolean = false)

/**
 * The microphone, for one clip at a time, at the best rate the phone
 * gives (the voice chain takes any), with Android's noise suppressor on
 * where there is one: the desktop's RNNoise is not in the app. Its own
 * thread reads; seconds() reports on the main thread.
 */
internal class VoiceRecorder(private val seconds: (Double) -> Unit) {
    companion object { const val MAX_SECONDS = 300 }
    private var record: AudioRecord? = null
    private var suppressor: NoiseSuppressor? = null
    private var thread: Thread? = null
    @Volatile private var running = false
    private val chunks = mutableListOf<ShortArray>()
    var rate = 0
        private set

    /** The caller has RECORD_AUDIO. Throws if the microphone can't be opened. */
    @SuppressLint("MissingPermission")
    fun start() {
        val (r, picked) = listOf(48000, 44100, 16000).firstNotNullOfOrNull { rate ->
            val size = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
            if (size <= 0) null else runCatching {
                AudioRecord(MediaRecorder.AudioSource.MIC, rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, maxOf(size, rate / 5))
            }.getOrNull()?.takeIf { it.state == AudioRecord.STATE_INITIALIZED }?.let { it to rate }
        } ?: error("The microphone could not be opened")
        record = r; rate = picked
        if (NoiseSuppressor.isAvailable()) suppressor = runCatching { NoiseSuppressor.create(r.audioSessionId)?.apply { enabled = true } }.getOrNull()
        synchronized(chunks) { chunks.clear() }
        running = true
        r.startRecording()
        val main = Handler(Looper.getMainLooper())
        thread = Thread({
            val buffer = ShortArray(picked / 10)
            var total = 0L
            var told = 0L
            while (running) {
                val n = r.read(buffer, 0, buffer.size)
                if (n <= 0) { if (n < 0) break else continue }
                synchronized(chunks) { chunks += buffer.copyOf(n) }
                total += n
                if (total - told >= picked / 4) { told = total; val s = total.toDouble() / picked; main.post { seconds(s) } }
                if (total >= picked.toLong() * MAX_SECONDS) break
            }
            running = false
            main.post { seconds(total.toDouble() / picked) }
        }, "ragtime-microphone").apply { start() }
    }

    val recording get() = running

    /** Stops, and gives the clip at rate. */
    fun stop(): ShortArray {
        running = false
        thread?.join(1000); thread = null
        record?.let { runCatching { it.stop() }; it.release() }; record = null
        suppressor?.release(); suppressor = null
        return synchronized(chunks) {
            val out = ShortArray(chunks.sumOf { it.size })
            var at = 0
            for (c in chunks) { c.copyInto(out, at); at += c.size }
            chunks.clear()
            out
        }
    }
}

/**
 * One clip played at a time through the speaker (16 kHz mono), with
 * audio focus held while it plays so other sound ducks. done comes on the
 * main thread, once, when it ends or is stopped.
 */
internal class VoicePlayer(context: Context) {
    private val audio = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private val attributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK).setAudioAttributes(attributes).build()
    private val main = Handler(Looper.getMainLooper())
    private var playing: Thread? = null
    @Volatile private var stopped = false

    fun play(sound: ShortArray, done: () -> Unit) {
        stop()
        if (sound.isEmpty()) { done(); return }
        val format = AudioFormat.Builder().setSampleRate(16000).setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build()
        val size = maxOf(AudioTrack.getMinBufferSize(16000, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT), 6400)
        val track = AudioTrack.Builder().setAudioAttributes(attributes).setAudioFormat(format)
            .setBufferSizeInBytes(size).setTransferMode(AudioTrack.MODE_STREAM).build()
        stopped = false
        audio.requestAudioFocus(focus)
        playing = Thread({
            try {
                track.play()
                var at = 0
                while (!stopped && at < sound.size) {
                    val n = track.write(sound, at, minOf(1600, sound.size - at))
                    if (n < 0) break
                    at += n
                }
                // What is in the track's buffer still plays.
                while (!stopped && track.playbackHeadPosition < at) Thread.sleep(20)
            } catch (_: Exception) {
            } finally {
                runCatching { track.stop() }; track.release()
                audio.abandonAudioFocusRequest(focus)
                main.post(done)
            }
        }, "ragtime-speaker").apply { start() }
    }

    fun stop() { stopped = true; playing?.join(500); playing = null }
}
