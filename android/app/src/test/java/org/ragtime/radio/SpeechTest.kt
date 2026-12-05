package org.ragtime.radio

import org.junit.Assert.*
import org.junit.Test

/** Who plays whom, and what is read aloud. */
class SpeechTest {
    private val voices = listOf("en-us-x-iob-local", "en-gb-x-gba-local", "en-au-x-aub-local")
    private fun cast() = Cast().apply { setVoices(voices, "en-us-x-iob-local") }
    private val hour = Cast.HOUR

    @Test fun theNarratorPlaysNoStation() {
        val cast = cast()
        assertEquals(Actor("en-us-x-iob-local"), cast.narrator)
        assertFalse(cast.narrator in cast.pool())
        assertEquals(voices.size*Cast.PITCHES.size*Cast.RATES.size-1, cast.pool().size)
        // The best actors come first: the other voices as they are.
        assertEquals(setOf(Actor("en-gb-x-gba-local"), Actor("en-au-x-aub-local")), cast.pool().take(2).toSet())
        for (i in 0 until 40) assertNotEquals(cast.narrator, cast.actorFor("K${i}ABC", i*1000L))
    }

    @Test fun stationsHeardTogetherSoundDifferent() {
        val cast = cast()
        val calls = (0 until 12).map { "W${it}QSO" }
        val actors = calls.map { cast.actorFor(it, 1000) }
        assertEquals(calls.size, actors.toSet().size)
        // The first few get voices at their own pitch and pace.
        val first = Cast().apply { setVoices(voices, "en-us-x-iob-local") }
        assertEquals(100, first.actorFor("KC2G", 0).pitch)
        assertEquals(100, first.actorFor("AG7EW", 0).pitch)
    }

    @Test fun aStationKeepsItsActor() {
        val cast = cast()
        val kc2g = cast.actorFor("KC2G", 0)
        cast.actorFor("AG7EW", 10)
        assertEquals(kc2g, cast.actorFor("kc2g", 5*hour))
        // And after a restart.
        val again = cast().apply { load(cast.save()) }
        assertEquals(kc2g, again.actorFor("KC2G", 6*hour))
        // The same call starts in the same place on another phone.
        assertEquals(kc2g, cast().actorFor("KC2G", 0))
    }

    @Test fun anActorIsTakenBackOnlyWhenAClashWouldBeHeard() {
        // One voice: the narrator's, so stations differ by pitch and pace alone.
        val cast = Cast().apply { setVoices(listOf("only"), "only") }
        val pool = cast.pool()
        val a = cast.actorFor("AAA1", 0)
        // Load a second station onto the same actor, as an old cast.json might.
        cast.load(cast.save()+"BBB2\t${a.voice}\t${a.pitch}\t${a.rate}\t0\t0\n")
        // Both heard within the hour: the one heard now is recast.
        val b = cast.actorFor("BBB2", 10)
        assertNotEquals(a, b)
        assertTrue(b in pool)
        assertEquals(a, cast.actorFor("AAA1", 20))
    }

    @Test fun pinnedActorsStay() {
        val cast = cast()
        val gba = Actor("en-gb-x-gba-local", 118, 112)
        cast.pin("N0DEMO", gba, 0)
        assertEquals(gba, cast.actorFor("N0DEMO", 1))
        // Nobody else gets a pinned actor, heard lately or not.
        for (i in 0 until 60) assertNotEquals(gba, cast.actorFor("K${i}XYZ", 100*hour))
        assertTrue(cast.roles().getValue("N0DEMO").pinned)
        assertTrue(cast().apply { load(cast.save()) }.roles().getValue("N0DEMO").pinned)
        // Unpinned, it is cast again.
        cast.pin("N0DEMO", null, 2)
        assertFalse("N0DEMO" in cast.roles())
        // Next steps through the pool.
        val now = cast.actorFor("W1AW", 3)
        val pool = cast.pool()
        assertEquals(pool[(pool.indexOf(now)+1)%pool.size], cast.next("W1AW", 4))
    }

    @Test fun aVoiceThatIsGoneIsRecast() {
        val cast = cast()
        cast.pin("KC2G", Actor("en-au-x-aub-local", 85, 100), 0)
        val fewer = Cast().apply { setVoices(listOf("en-us-x-iob-local", "en-gb-x-gba-local"), "en-gb-x-gba-local"); load(cast.save()) }
        val now = fewer.actorFor("KC2G", 1)
        assertNotEquals("en-au-x-aub-local", now.voice)
        assertFalse(fewer.roles().getValue("KC2G").pinned)
    }

    @Test fun noVoicesStillMakesActors() {
        val cast = Cast().apply { setVoices(emptyList(), "") }
        assertEquals("", cast.narrator.voice)
        assertNotEquals(cast.narrator, cast.actorFor("KC2G", 0))
        cast.load("garbage\nKC2G\tx\tnope\t1\t2\t0\n")
        assertTrue(cast.roles().isEmpty())
    }

    private fun line(id: Long, from: String, text: String, to: String = "", ours: Boolean = false, kind: Int = 0, past: Boolean = false, time: Long = id*1000) =
        ChatRow(id, from, text, to, ours, time, "", kind, past)
    private val net = RadioSnapshot(ready=true, dataUp=true)

    @Test fun whatWasThereAtTheStartIsNotRead() {
        val reader = ReadAloud()
        val history = net.copy(broadcast=listOf(line(1, "W1QSO", "old", "N0DEMO")), session=listOf(line(2, "K7QTH", "older")))
        assertTrue(reader.update(history, "N0DEMO", ReadMode.Everything).isEmpty())
        assertTrue(reader.update(history, "N0DEMO", ReadMode.Everything).isEmpty())
    }

    @Test fun theModesReadWhatTheySay() {
        val heard = net.copy(broadcast=listOf(line(1, "W1QSO", "CQ CQ"), line(2, "K7QTH", "for you", "N0DEMO"),
            line(3, "DL3QRM", "for him", "W1QSO"), line(4, "N0DEMO", "mine", ours=true), line(5, "F5QRN", "a file", kind=1)))
        fun read(mode: ReadMode) = ReadAloud().run { update(net, "N0DEMO", mode); update(heard, "N0DEMO", mode) }
        assertTrue(read(ReadMode.Off).isEmpty())
        assertEquals(listOf(Utterance("K7QTH", "for you", true)), read(ReadMode.Mine))
        assertEquals(listOf(Utterance("W1QSO", "CQ CQ", true), Utterance("K7QTH", "for you", true), Utterance("DL3QRM", "@W1QSO for him", true)),
            read(ReadMode.Everything))
    }

    @Test fun offStillKeepsUp() {
        // Turned on later, it reads what comes after, not what came while off.
        val reader = ReadAloud()
        reader.update(net, "N0DEMO", ReadMode.Off)
        val one = net.copy(broadcast=listOf(line(1, "W1QSO", "while off", "N0DEMO")))
        assertTrue(reader.update(one, "N0DEMO", ReadMode.Off).isEmpty())
        val two = one.copy(broadcast=one.broadcast+line(2, "W1QSO", "now on", "N0DEMO"))
        assertEquals(listOf("now on"), reader.update(two, "N0DEMO", ReadMode.Mine).map { it.text })
    }

    @Test fun aRagchewIsReadWithItsCallOnceAndItsLogNever() {
        val reader = ReadAloud()
        reader.update(net, "N0DEMO", ReadMode.Mine)
        val started = net.copy(active=true, phase=2, peer="K7QTH", incoming=true,
            session=listOf(line(10, "K7QTH", "from last week", past=true)))
        assertEquals(listOf(Utterance("", "K7QTH called you.", false, true)), reader.update(started, "N0DEMO", ReadMode.Mine))
        val said = started.copy(session=started.session+line(11, "K7QTH", "Hello")+line(12, "K7QTH", "how copy?")+
            line(13, "N0DEMO", "fine", ours=true)+line(14, "K7QTH", "note.txt", kind=1))
        assertEquals(listOf(Utterance("K7QTH", "Hello", true), Utterance("K7QTH", "how copy?", false)), reader.update(said, "N0DEMO", ReadMode.Mine))
        // Lines apart are said with the call again.
        val later = said.copy(session=said.session+line(15, "K7QTH", "73", time=15_000+Cast.HOUR))
        assertEquals(listOf(Utterance("K7QTH", "73", true)), reader.update(later, "N0DEMO", ReadMode.Mine))
    }

    @Test fun aFloodIsCutToItsLastLines() {
        val reader = ReadAloud()
        reader.update(net, "N0DEMO", ReadMode.Everything)
        val flood = net.copy(broadcast=(1L..20L).map { line(it, "W1QSO", "line $it") })
        val said = reader.update(flood, "N0DEMO", ReadMode.Everything)
        assertEquals(ReadAloud.MAX_AT_ONCE, said.size)
        assertEquals("line 20", said.last().text)
        assertTrue(said.first().announce)
        assertFalse(said.last().announce)
    }

    private fun picture(id: Long, from: String, file: String = "", ours: Boolean = false, past: Boolean = false, time: Long = id*1000) =
        ChatRow(id, from, "shack.j2k", "", ours, time, "", 1, past, file, "", picture=true)
    private fun transfer(key: String, size: Long) = TransferRow(key, "Broadcast", "shack.j2k", "", "Coming", "", size, 0, 0,
        ours=false, live=true, checked=false, receive=false, decline=false, cancel=false, resume=false, forget=false, error="", picture=true)

    @Test fun aPictureIsToldOnceAsItStartsToCome() {
        val reader = ReadAloud()
        val before = net.copy(broadcast=listOf(picture(1, "W1QSO", "b:1")), files=listOf(transfer("b:1", 4000)))
        // One there at the start is not told.
        assertTrue(reader.update(before, "N0DEMO", ReadMode.Everything).isEmpty())
        val coming = before.copy(broadcast=before.broadcast+picture(2, "K7QTH", "b:2")+line(3, "K7QTH", "my shack"),
            files=before.files+transfer("b:2", 8200))
        assertEquals(listOf(Utterance("", "K7QTH sent a picture, 8 kilobytes.", false, true), Utterance("K7QTH", "my shack", true)),
            reader.update(coming, "N0DEMO", ReadMode.Everything))
        // Whole now, its key gone: not told again.
        val whole = coming.copy(broadcast=listOf(picture(1, "W1QSO"), picture(2, "K7QTH"), line(3, "K7QTH", "my shack")), files=emptyList())
        assertTrue(reader.update(whole, "N0DEMO", ReadMode.Everything).isEmpty())
    }

    @Test fun picturesFollowTheReadMode() {
        val d2g = net.copy(broadcast=listOf(picture(1, "K7QTH", "b:1"), picture(2, "N0DEMO", "b:2", ours=true)))
        fun read(snapshot: RadioSnapshot, mode: ReadMode) = ReadAloud().run { update(net, "N0DEMO", mode); update(snapshot, "N0DEMO", mode) }
        assertEquals(listOf("K7QTH sent a picture."), read(d2g, ReadMode.Everything).map { it.text })
        assertTrue(read(d2g, ReadMode.Mine).isEmpty())
        assertTrue(read(d2g, ReadMode.Off).isEmpty())
        // In a ragchew a picture is to us; its log's and a whole one's are not told.
        val chew = net.copy(active=true, phase=2, peer="K7QTH",
            session=listOf(picture(5, "K7QTH", past=true), picture(6, "K7QTH"), picture(7, "K7QTH", "s:3")), files=listOf(transfer("s:3", 600)))
        assertEquals(listOf("K7QTH sent a picture, 600 bytes."), read(chew, ReadMode.Mine).map { it.text })
    }

    @Test fun sizesInWords() {
        assertEquals("", ReadAloud.sizeWords(0))
        assertEquals("1 byte", ReadAloud.sizeWords(1))
        assertEquals("1023 bytes", ReadAloud.sizeWords(1023))
        assertEquals("1 kilobyte", ReadAloud.sizeWords(1024))
        assertEquals("32 kilobytes", ReadAloud.sizeWords(32 * 1024 + 100))
    }

    @Test fun describeReadsTheSendersNearestLine() {
        val shot = picture(10, "K7QTH", time=100_000)
        val rows = listOf(line(1, "K7QTH", "too early", time=100_000-Captions.CAPTION_MS-1), line(2, "W1QSO", "not the sender", time=99_000),
            line(3, "K7QTH", "before", time=90_000), shot, line(4, "K7QTH", "my new antenna", time=95_000+10_000))
        assertEquals("my new antenna", Captions.of(rows, shot)?.text)
        assertEquals(Utterance("K7QTH", "my new antenna", true), Captions.describe(rows, shot, "N0DEMO"))
        // A tie goes to the line after: a caption usually follows its picture.
        val tie = listOf(line(1, "K7QTH", "earlier", time=95_000), shot, line(2, "K7QTH", "later", time=105_000))
        assertEquals("later", Captions.of(tie, shot)?.text)
        // No words near it: the narrator says so.
        val none = listOf(line(1, "W1QSO", "hi", time=100_000), shot)
        assertEquals(Utterance("", "K7QTH sent no words with this picture.", false, true), Captions.describe(none, shot, "N0DEMO"))
        // Another picture's line is not a caption, nor a blank one.
        assertNull(Captions.of(listOf(shot, picture(11, "K7QTH", time=101_000), line(5, "K7QTH", " ", time=100_500)), shot))
    }

    @Test fun theCastIsTheSameOnEveryPhone() {
        assertEquals(Cast.hash("KC2G"), Cast.hash("kc2g"))
        assertNotEquals(Cast.hash("KC2G"), Cast.hash("AG7EW"))
        assertTrue(Cast.hash("W1AW") >= 0)
        assertEquals(ReadMode.Mine, ReadMode.of(null))
        assertEquals(ReadMode.Everything, ReadMode.of("Everything"))
    }

    @Test fun aCommandIsTheWholeUtterance() {
        assertEquals(Spoken.Send, Spoken.of("Send it."))
        assertEquals(Spoken.Send, Spoken.of("  send   IT "))
        assertEquals(Spoken.Scratch, Spoken.of("Scratch that!"))
        assertEquals(Spoken.ReadBack, Spoken.of("read it back"))
        assertEquals(Spoken.Words, Spoken.of("send it to kilo charlie two golf"))
        assertEquals(Spoken.Words, Spoken.of("I will send it later"))
    }

    @Test fun dictationJoinsTheDraft() {
        assertEquals("KC2G", DictationText.join("", " KC2G "))
        assertEquals("hello KC2G", DictationText.join("hello  ", "KC2G"))
        assertEquals("hello", DictationText.join("hello", "  "))
        val bias = DictationText.biasing(listOf("kc2g", "KC2G", ""))
        assertTrue("send it" in bias && "Kilo" in bias && "KC2G" in bias)
        assertEquals(1, bias.count { it == "KC2G" })
    }
}
