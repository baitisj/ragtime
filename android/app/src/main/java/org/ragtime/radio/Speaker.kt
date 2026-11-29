package org.ragtime.radio

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import android.speech.tts.Voice
import java.io.File
import java.util.Locale

/**
 * Says what ReadAloud finds, each station in its actor's voice (Speech.kt),
 * through the phone's own text-to-speech engine. Only voices on the phone
 * are used, never one that needs the network, in the phone's language and
 * any accent of it. Other sound ducks while a line is said. The cast is
 * kept in cast.json in the app's files, so a station keeps its voice.
 * Callable from any thread.
 */
internal class Speaker(context: Context, private val castFile: File) {
    private val app = context.applicationContext
    private val audio = app.getSystemService(AudioManager::class.java)
    private val attributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANT)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK).setAudioAttributes(attributes).build()
    val cast = Cast()
    private var engine: TextToSpeech? = null
    private var ready = false
    private var byName = emptyMap<String, Voice>()
    // Lines that came before the engine was up: the last few, said once it is.
    private val waiting = ArrayDeque<Pair<Utterance, Boolean>>()
    private var pending = 0
    private var serial = 0L
    /** Why nothing can be said, or empty. */
    @Volatile var problem = ""
        private set
    /** Something is being said (for a Hush button). */
    @Volatile var speaking = false
        private set
    /** Told when speaking starts or stops, on whatever thread the engine calls from. */
    var onSpeaking: (Boolean) -> Unit = {}

    init {
        runCatching { if (castFile.exists()) cast.load(castFile.readText()) }
    }

    @Synchronized fun start() {
        if (engine != null) return
        problem = ""
        engine = TextToSpeech(app) { status -> started(status) }
    }

    private fun started(status: Int) {
        val said: List<Pair<Utterance, Boolean>>
        synchronized(this) {
            val tts = engine ?: return
            if (status != TextToSpeech.SUCCESS) { problem = "This phone has no text-to-speech engine that will start"; engine = null; runCatching { tts.shutdown() }; return }
            tts.setAudioAttributes(attributes)
            tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
                override fun onStart(id: String?) {}
                override fun onDone(id: String?) { finished() }
                @Deprecated("Deprecated in Java") override fun onError(id: String?) { finished() }
                override fun onError(id: String?, code: Int) { finished() }
                override fun onStop(id: String?, interrupted: Boolean) { finished() }
            })
            val language = Locale.getDefault().language
            val local = runCatching { tts.voices }.getOrNull().orEmpty().filter {
                !it.isNetworkConnectionRequired && it.features?.contains(TextToSpeech.Engine.KEY_FEATURE_NOT_INSTALLED) != true && it.locale?.language == language
            }
            byName = local.associateBy { it.name }
            cast.setVoices(local.map { it.name }, runCatching { tts.defaultVoice?.name }.getOrNull() ?: "")
            ready = true
            said = waiting.toList()
            waiting.clear()
        }
        for ((utterance, phonetics) in said) say(utterance, phonetics)
    }

    /** Queues a line behind any being said. */
    fun say(utterance: Utterance, phonetics: Boolean) {
        val now = System.currentTimeMillis()
        val words: String
        val actor: Actor
        synchronized(this) {
            val tts = engine ?: return
            if (!ready) { waiting.addLast(utterance to phonetics); while (waiting.size > ReadAloud.MAX_AT_ONCE) waiting.removeFirst(); return }
            actor = if (utterance.narrator) cast.narrator else cast.actorFor(utterance.call, now)
            val line = speakable(utterance.text, phonetics)
            words = if (utterance.announce && utterance.call.isNotEmpty()) speakable(utterance.call, phonetics) + ". " + line else line
            if (words.isBlank()) return
            byName[actor.voice]?.let { tts.setVoice(it) }
            tts.setPitch(actor.pitch/100f)
            tts.setSpeechRate(actor.rate/100f)
            if (pending++ == 0) { audio.requestAudioFocus(focus); speaking = true; onSpeaking(true) }
            if (tts.speak(words, TextToSpeech.QUEUE_ADD, null, "r${serial++}") != TextToSpeech.SUCCESS) finishedLocked()
        }
        if (!utterance.narrator) save()
    }

    /** A sample of a station's actor, for the operator choosing one. */
    fun preview(call: String, actor: Actor, phonetics: Boolean) {
        synchronized(this) {
            val tts = engine ?: return
            if (!ready) return
            tts.stop()
            pending = 0
            byName[actor.voice]?.let { tts.setVoice(it) }
            tts.setPitch(actor.pitch/100f)
            tts.setSpeechRate(actor.rate/100f)
            if (pending++ == 0) { audio.requestAudioFocus(focus); speaking = true; onSpeaking(true) }
            tts.speak("This is " + speakable(call, phonetics) + ".", TextToSpeech.QUEUE_FLUSH, null, "p${serial++}")
        }
    }

    /** Stops what is being said and drops what waits. */
    @Synchronized fun hush() {
        waiting.clear()
        runCatching { engine?.stop() }
        pending = 0
        released()
    }

    @Synchronized fun shutdown() {
        hush()
        runCatching { engine?.shutdown() }
        engine = null; ready = false
    }

    /** How an actor sounds, in words: "English (United Kingdom), higher, quicker". */
    fun describe(actor: Actor): String {
        val voice = byName[actor.voice]
        val name = voice?.locale?.getDisplayName(Locale.getDefault()) ?: "The phone's voice"
        val same = byName.values.filter { it.locale == voice?.locale }.map { it.name }.sorted()
        val number = if (same.size > 1) " ${same.indexOf(actor.voice)+1}" else ""
        val pitch = when { actor.pitch < 90 -> "low"; actor.pitch < 100 -> "lower"; actor.pitch > 120 -> "high"; actor.pitch > 100 -> "higher"; else -> "" }
        val rate = when { actor.rate < 100 -> "slower"; actor.rate > 100 -> "quicker"; else -> "" }
        return listOf(name+number, pitch, rate).filter { it.isNotEmpty() }.joinToString(", ")
    }

    /** The operator's pick, or null to let Raggety cast the station again. */
    fun pin(call: String, actor: Actor?) { cast.pin(call, actor, System.currentTimeMillis()); save() }

    private fun save() { runCatching { castFile.parentFile?.mkdirs(); castFile.writeText(cast.save()) } }

    @Synchronized private fun finished() = finishedLocked()
    private fun finishedLocked() { if (pending > 0 && --pending == 0) released() }
    private fun released() {
        audio.abandonAudioFocusRequest(focus)
        if (speaking) { speaking = false; onSpeaking(false) }
    }

    private fun speakable(text: String, phonetics: Boolean) =
        runCatching { String(NativeCore.speakable(text.toByteArray(), phonetics)) }.getOrDefault(text)
}
