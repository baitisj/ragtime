package org.ragtime.radio

import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer

/**
 * Dictation into the entry line with the phone's own speech recogniser,
 * on the phone where Android can (12 and later), told to expect callsigns
 * and the phonetic alphabet (13 and later). What it hears goes through
 * core's speech::Lexicon ("kilo charlie two golf" is KC2G) and into the
 * draft: nothing is sent unless the operator presses Send or says
 * "send it" (Spoken in Speech.kt). Main thread only, as Android asks.
 */
internal class Dictation(private val context: Context) {
    private var recognizer: SpeechRecognizer? = null
    /** Listening now. */
    var listening = false
        private set

    fun available(): Boolean =
        SpeechRecognizer.isRecognitionAvailable(context) ||
            (Build.VERSION.SDK_INT >= 31 && SpeechRecognizer.isOnDeviceRecognitionAvailable(context))

    /**
     * Listens for one utterance. partial: the words so far; heard: the
     * whole utterance, as ham text, with what it means; failed: why not.
     */
    fun listen(calls: List<String>, partial: (String) -> Unit, heard: (String, Spoken) -> Unit, failed: (String) -> Unit) {
        cancel()
        // On the phone where it can be: nothing said leaves it.
        val r = if (Build.VERSION.SDK_INT >= 31 && SpeechRecognizer.isOnDeviceRecognitionAvailable(context))
            SpeechRecognizer.createOnDeviceSpeechRecognizer(context) else SpeechRecognizer.createSpeechRecognizer(context)
        recognizer = r
        listening = true
        r.setRecognitionListener(object : RecognitionListener {
            override fun onReadyForSpeech(params: Bundle?) {}
            override fun onBeginningOfSpeech() {}
            override fun onRmsChanged(rmsdB: Float) {}
            override fun onBufferReceived(buffer: ByteArray?) {}
            override fun onEndOfSpeech() {}
            override fun onEvent(eventType: Int, params: Bundle?) {}
            override fun onPartialResults(results: Bundle?) { first(results)?.let { partial(it) } }
            override fun onResults(results: Bundle?) {
                done()
                val words = first(results) ?: return failed("Nothing was heard")
                val spoken = Spoken.of(words)
                heard(if (spoken == Spoken.Words) ham(words) else "", spoken)
            }
            override fun onError(error: Int) { done(); failed(reason(error)) }
        })
        val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH)
            .putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            .putExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, true)
            .putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true)
            .putExtra(RecognizerIntent.EXTRA_CALLING_PACKAGE, context.packageName)
        if (Build.VERSION.SDK_INT >= 33)
            intent.putStringArrayListExtra(RecognizerIntent.EXTRA_BIASING_STRINGS, ArrayList(DictationText.biasing(calls)))
        r.startListening(intent)
    }

    /** Stops listening and takes what was heard so far. */
    fun stop() { recognizer?.stopListening() }

    /** Stops listening and drops it. */
    fun cancel() { recognizer?.let { it.cancel(); it.destroy() }; recognizer = null; listening = false }

    private fun done() { val r = recognizer; recognizer = null; listening = false; r?.destroy() }

    private fun first(results: Bundle?) =
        results?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)?.firstOrNull()?.takeIf { it.isNotBlank() }

    private fun ham(words: String) = runCatching { String(NativeCore.dictated(words.toByteArray())) }.getOrDefault(words)

    private fun reason(error: Int) = when (error) {
        SpeechRecognizer.ERROR_NO_MATCH, SpeechRecognizer.ERROR_SPEECH_TIMEOUT -> "Nothing was heard"
        SpeechRecognizer.ERROR_INSUFFICIENT_PERMISSIONS -> "Raggety may not use the microphone"
        SpeechRecognizer.ERROR_NETWORK, SpeechRecognizer.ERROR_NETWORK_TIMEOUT -> "The recogniser needs the network, and has none"
        SpeechRecognizer.ERROR_RECOGNIZER_BUSY -> "The recogniser is busy"
        SpeechRecognizer.ERROR_AUDIO -> "The microphone could not be read"
        else -> "Dictation stopped (error $error)"
    }
}
