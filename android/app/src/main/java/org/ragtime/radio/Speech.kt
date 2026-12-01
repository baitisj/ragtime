package org.ragtime.radio

/**
 * Reading the net aloud. Each station gets a voice actor of its own, a
 * voice of the phone's text-to-speech engine at a pitch and a pace, so
 * stations can be told apart by ear. The narrator, the engine's own voice
 * as it stands, is kept for Raggety's own words ("K7QTH called you") and
 * is never a station's. Nothing here touches Android: Speaker.kt does the
 * speaking.
 */
internal enum class ReadMode(val label: String) {
    Off("Off"), Mine("To me"), Everything("Everything");
    companion object { fun of(name: String?) = values().firstOrNull { it.name==name } ?: Mine }
}

/** A voice, with its pitch and pace in percent of the engine's own. */
internal data class Actor(val voice: String, val pitch: Int = 100, val rate: Int = 100) {
    val key: String get() = "$voice|$pitch|$rate"
}

/** One line to say. announce: say who it is first. narrator: Raggety speaking, not a station. */
internal data class Utterance(val call: String, val text: String, val announce: Boolean, val narrator: Boolean = false)

/**
 * Who plays whom. A new station gets the first actor no station heard in
 * the last hour plays, best actors first: every voice at its own pitch and
 * pace, then each pitch and pace in turn. Where it starts among the voices
 * comes from the callsign, so the same station tends to get the same voice
 * on every phone. Once cast, a station keeps its actor (kept on disk with
 * save and load) unless another station heard in the last hour has it.
 * The operator can pin an actor to a station, which nothing else takes.
 */
internal class Cast {
    internal data class Role(val actor: Actor, val heard: Long, val pinned: Boolean)
    companion object {
        /** Pitches and paces, the nearest to the engine's own first. */
        val PITCHES = listOf(100, 85, 118, 92, 125, 80)
        val RATES = listOf(100, 112, 92)
        const val HOUR = 3_600_000L
        const val MONTH = 30L*24*HOUR

        /** FNV-1a over the callsign's upper-case bytes: the same on every phone. */
        fun hash(call: String): Int {
            var h = 0x811c9dc5.toInt()
            for (b in call.uppercase().toByteArray()) { h = h xor (b.toInt() and 0xff); h *= 0x01000193 }
            return h and 0x7fffffff
        }
    }

    private val roles = HashMap<String, Role>()
    private var voices: List<String> = listOf("")
    var narrator = Actor("")
        private set

    /**
     * The voices the engine has (by name), and the one it speaks with as it
     * stands, the narrator's. A station cast with a voice that is gone is
     * cast again when next heard.
     */
    @Synchronized fun setVoices(names: List<String>, narratorVoice: String) {
        voices = names.filter { it.isNotEmpty() }.distinct().sorted().ifEmpty { listOf("") }
        narrator = Actor(if(narratorVoice in voices) narratorVoice else voices.first())
    }

    /** Every actor there is, best first, the narrator left out. */
    @Synchronized fun pool(): List<Actor> = order(0)

    private fun order(start: Int): List<Actor> {
        val out = ArrayList<Actor>()
        for (rate in RATES) for (pitch in PITCHES) for (i in voices.indices) {
            val actor = Actor(voices[(i+start)%voices.size], pitch, rate)
            if (actor != narrator) out += actor
        }
        return out
    }

    /** The actor for a station heard now, casting it if it needs one. */
    @Synchronized fun actorFor(call: String, now: Long): Actor {
        val key = call.uppercase()
        val held = roles[key]
        val others = roles.filterKeys { it != key }
        fun clashes(actor: Actor) = others.values.any { it.actor == actor && (it.pinned || now-it.heard < HOUR) }
        val actor = if (held != null && held.actor.voice in voices && (held.pinned || !clashes(held.actor))) held.actor else {
            val candidates = order(hash(key)%voices.size).ifEmpty { listOf(narrator) }
            candidates.firstOrNull { c -> others.values.none { it.actor == c && (it.pinned || now-it.heard < MONTH) } }
                ?: candidates.firstOrNull { !clashes(it) } ?: candidates.first()
        }
        roles[key] = Role(actor, now, held?.pinned == true && held.actor == actor)
        return actor
    }

    /** The operator's pick for a station; null lets Raggety cast it again. */
    @Synchronized fun pin(call: String, actor: Actor?, now: Long) {
        val key = call.uppercase()
        if (actor == null) { roles.remove(key); return }
        roles[key] = Role(actor, roles[key]?.heard ?: now, true)
    }

    /** The actor after this station's in the pool, for the operator trying voices. */
    @Synchronized fun next(call: String, now: Long): Actor {
        val all = pool().ifEmpty { listOf(narrator) }
        val current = roles[call.uppercase()]?.actor ?: actorFor(call, now)
        return all[(all.indexOf(current)+1)%all.size]
    }

    @Synchronized fun roles(): Map<String, Role> = HashMap(roles)

    /** One line a station: call, voice, pitch, pace, last heard, pinned. */
    @Synchronized fun save(): String = roles.entries.sortedBy { it.key }.joinToString("") { (call, r) ->
        "$call\t${r.actor.voice}\t${r.actor.pitch}\t${r.actor.rate}\t${r.heard}\t${if(r.pinned) 1 else 0}\n"
    }

    @Synchronized fun load(text: String) {
        roles.clear()
        for (line in text.lines()) {
            val f = line.split('\t')
            if (f.size < 6 || f[0].isEmpty()) continue
            val pitch = f[2].toIntOrNull() ?: continue
            val rate = f[3].toIntOrNull() ?: continue
            roles[f[0]] = Role(Actor(f[1], pitch, rate), f[4].toLongOrNull() ?: 0, f[5] == "1")
        }
    }
}

/**
 * Finds what to read aloud in each new snapshot, told every snapshot as
 * AlertTracker is: what was there when the connection started, and what a
 * new ragchew reads back from its log, is never read. Our own lines are
 * not read. A station's call is said before its line unless it said the
 * line before too, in the same place and lately. A picture arriving is
 * told in the narrator's voice ("K7QTH sent a picture, 8 kilobytes"),
 * once, when it starts to come; Captions finds the words that go with it.
 */
internal class ReadAloud {
    companion object {
        /** A burst of lines at once (a repair, a busy net) is cut to its last few. */
        const val MAX_AT_ONCE = 6
        const val AGAIN_MS = 120_000L

        /** "8 kilobytes", "1 kilobyte", "600 bytes"; empty when the size isn't known. */
        fun sizeWords(bytes: Long): String = when {
            bytes <= 0 -> ""
            bytes < 1024 -> if (bytes == 1L) "1 byte" else "$bytes bytes"
            else -> Math.round(bytes / 1024.0).let { if (it == 1L) "1 kilobyte" else "$it kilobytes" }
        }
        fun pictureLine(from: String, bytes: Long): String =
            sizeWords(bytes).let { if (it.isEmpty()) "$from sent a picture." else "$from sent a picture, $it." }
    }
    private var primed = false
    private var broadcastSeen = 0L
    private var sessionSeen = 0L
    private var inRagchewWith = ""
    private var lastCall = ""
    private var lastPlace = ""
    private var lastTime = 0L
    // Pictures told of (or there at the start): "b" and a broadcast row's id,
    // or a ragchew picture's file key while it comes.
    private val picturesSeen = HashSet<String>()

    fun reset() { primed=false;broadcastSeen=0;sessionSeen=0;inRagchewWith="";lastCall="";lastPlace="";lastTime=0;picturesSeen.clear() }

    private fun pictureKey(place: String, row: ChatRow): String? = when {
        !row.picture || row.kind != 1 -> null
        place == "Broadcast" -> "b${row.id}"
        row.file.isNotEmpty() && !row.past -> row.file
        else -> null   // a ragchew picture already whole, or from its log: told while it came, or never
    }

    fun update(s: RadioSnapshot, call: String, mode: ReadMode): List<Utterance> {
        val broadcastMax = s.broadcast.maxOfOrNull { it.id } ?: 0L
        val sessionMax = s.session.filter { it.kind==0 }.maxOfOrNull { it.id } ?: 0L
        val connected = if(s.phase==2) s.peer else ""
        val out = mutableListOf<Utterance>()
        val newPictures = mutableListOf<Pair<String, ChatRow>>()
        for (row in s.broadcast) pictureKey("Broadcast", row)?.let { if (picturesSeen.add(it)) newPictures += "Broadcast" to row }
        for (row in s.session) pictureKey("Ragchew", row)?.let { if (picturesSeen.add(it)) newPictures += "Ragchew" to row }
        if (primed && mode != ReadMode.Off) {
            if (connected.isNotEmpty() && connected != inRagchewWith && s.incoming)
                out += Utterance("", "$connected called you.", announce=false, narrator=true)
            val lines = mutableListOf<Pair<String, ChatRow>>()
            for (row in s.broadcast) if (row.id>broadcastSeen && !row.ours && row.kind==0 &&
                (mode==ReadMode.Everything || (row.to==call && call.isNotEmpty()))) lines += "Broadcast" to row
            for (row in s.session) if (row.id>sessionSeen && !row.ours && row.kind==0 && !row.past) lines += "Ragchew" to row
            // A picture on D2G is told with Everything, as its lines are; one in a ragchew is to us.
            for ((place, row) in newPictures) if (!row.ours && (place == "Ragchew" || mode == ReadMode.Everything)) lines += place to row
            for ((place, row) in lines.sortedBy { it.second.time }) {
                if (row.kind == 1) {
                    val size = s.files.firstOrNull { it.key == row.file && row.file.isNotEmpty() }?.size ?: 0L
                    out += Utterance("", pictureLine(row.from, size), announce=false, narrator=true)
                    // The station's next words come in its own voice, so with its call.
                    lastCall=""
                    continue
                }
                val again = row.from==lastCall && place==lastPlace && row.time-lastTime < AGAIN_MS
                // A line to someone else says so; one to us needs no telling.
                val text = if (row.to.isNotEmpty() && row.to != call) "@${row.to} ${row.text}" else row.text
                out += Utterance(row.from, text, announce=!again)
                lastCall=row.from;lastPlace=place;lastTime=row.time
            }
        }
        primed=true;broadcastSeen=maxOf(broadcastSeen,broadcastMax);sessionSeen=maxOf(sessionSeen,sessionMax);inRagchewWith=connected
        if (out.size <= MAX_AT_ONCE) return out
        val kept = out.takeLast(MAX_AT_ONCE).toMutableList()
        if (!kept[0].narrator) kept[0] = kept[0].copy(announce=true)
        return kept
    }
}

/**
 * A picture's caption, for Describe: the line its sender wrote nearest to
 * it, before or after, within CAPTION_MS, in the same place. Raggety never
 * guesses at what is in a picture; it reads what the sender said about it.
 */
internal object Captions {
    const val CAPTION_MS = 120_000L

    fun of(rows: List<ChatRow>, picture: ChatRow): ChatRow? =
        rows.filter { it.kind == 0 && it.from.equals(picture.from, ignoreCase = true) && it.text.isNotBlank() &&
            Math.abs(it.time - picture.time) <= CAPTION_MS }
            .minWithOrNull(compareBy<ChatRow> { Math.abs(it.time - picture.time) }.thenBy { if (it.time >= picture.time) 0 else 1 })

    /** What Describe says: the caption in the sender's own voice, or the narrator saying there is none. */
    fun describe(rows: List<ChatRow>, picture: ChatRow, call: String): Utterance {
        val caption = of(rows, picture)
        val who = if (picture.ours) "You" else picture.from
        return if (caption == null) Utterance("", "$who sent no words with this picture.", announce=false, narrator=true)
        else {
            val text = if (caption.to.isNotEmpty() && caption.to != call) "@${caption.to} ${caption.text}" else caption.text
            if (picture.ours) Utterance("", text, announce=false, narrator=true) else Utterance(caption.from, text, announce=true)
        }
    }
}

/** What a dictated utterance means when it is a command, not words for the line. */
internal enum class Spoken { Words, Send, Scratch, ReadBack;
    companion object {
        /** Only the whole utterance counts, so "send it to KC2G" is words. */
        fun of(heard: String): Spoken = when (heard.lowercase().filter { it.isLetter() || it == ' ' }.trim().replace(Regex(" +"), " ")) {
            "send it", "send" -> Send
            "scratch that", "scratch it", "clear it" -> Scratch
            "read it back", "read back", "read it" -> ReadBack
            else -> Words
        }
    }
}

internal object DictationText {
    /** The words the recogniser is told to expect: the commands, the phonetic alphabet, and the calls about. */
    fun biasing(calls: List<String>): List<String> =
        listOf("send it", "scratch that", "read it back", "seventy-three", "stroke", "niner") +
            listOf("Alfa","Bravo","Charlie","Delta","Echo","Foxtrot","Golf","Hotel","India","Juliett","Kilo","Lima","Mike",
                "November","Oscar","Papa","Quebec","Romeo","Sierra","Tango","Uniform","Victor","Whiskey","X-ray","Yankee","Zulu") +
            calls.filter { it.isNotEmpty() }.map { it.uppercase() }.distinct().take(30)

    /** The draft with dictated text added after it. */
    fun join(draft: String, words: String): String {
        val w = words.trim()
        if (w.isEmpty()) return draft
        if (draft.isBlank()) return w
        return draft.trimEnd() + " " + w
    }
}
