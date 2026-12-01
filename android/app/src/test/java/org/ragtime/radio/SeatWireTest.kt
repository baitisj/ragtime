package org.ragtime.radio

import java.util.Base64
import org.json.JSONObject
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The desktop seat's wire, the phone's end, against a desktop played by hand: the lines core's client::Wire sends. */
class SeatWireTest {
    private fun lines(wire:SeatWire)=String(wire.output(),Charsets.UTF_8).split('\n').filter { it.isNotEmpty() }.map { JSONObject(it) }
    private fun feed(wire:SeatWire,vararg messages:JSONObject)=feedAt(wire,1000,*messages)
    private fun feedAt(wire:SeatWire,now:Long,vararg messages:JSONObject) {
        val bytes=messages.joinToString("") { it.toString()+"\n" }.toByteArray(Charsets.UTF_8)
        wire.receive(bytes,bytes.size,now)
    }
    /** Paired and welcomed at now. */
    private fun readyWire(now:Long=1000):SeatWire {
        val wire=SeatWire("Pixel","123456","","")
        val server="0123456789abcdef0123456789abcdef"
        feedAt(wire,now,JSONObject().put("t","hello").put("seat",1).put("call","AG7EW").put("nonce",server))
        val client=lines(wire).single().getString("nonce")
        val token=SeatWire.hmac("123456","token|$server|$client")
        feedAt(wire,now,JSONObject().put("t","welcome").put("id","00112233aabbccdd").put("proof",SeatWire.hmac(token,"server|$client|$server")))
        assertEquals(SeatWire.State.Ready,wire.state)
        return wire
    }

    @Test fun hmacIsRfc4231s() {
        assertEquals("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",SeatWire.hmac("Jefe","what do ya want for nothing?"))
        // The same as core's for an empty key: zeros either way.
        assertEquals("b613679a0814d9ec772f95d778c35fc5ff1697c493715653c6c712144292c5ad",SeatWire.hmac("",""))
    }

    @Test fun sentPathFindsTheFile() {
        assertEquals("/a/b.bin",SeatWire.sentPath("file-broadcast","/a/b.bin"))
        assertEquals("/a/b.sot",SeatWire.sentPath("voice-offer","W1AW\u0000/a/b.sot"))
        assertEquals("",SeatWire.sentPath("file-receive","s:3"))
    }

    @Test fun pairsAndFollowsTheSnapshot() {
        val wire=SeatWire("Pixel","123456","","")
        val server="0123456789abcdef0123456789abcdef"
        feed(wire,JSONObject().put("t","hello").put("seat",1).put("program","Ragtime 0.4.0").put("call","AG7EW").put("nonce",server).put("pairing",true))
        val pair=lines(wire).single()
        assertEquals("pair",pair.getString("t"))
        assertEquals("Pixel",pair.getString("name"))
        val client=pair.getString("nonce")
        assertEquals(SeatWire.hmac("123456","pair|$server|$client"),pair.getString("proof"))
        val token=SeatWire.hmac("123456","token|$server|$client")
        assertEquals(token,wire.token)
        // A desktop that can't prove the code is turned away.
        val wrong=SeatWire("Pixel","123456","","")
        feed(wrong,JSONObject().put("t","hello").put("seat",1).put("nonce",server))
        lines(wrong)
        feed(wrong,JSONObject().put("t","welcome").put("id","00112233aabbccdd").put("proof","00"))
        assertEquals(SeatWire.State.Refused,wrong.state)
        assertEquals("protocol",wrong.reason)

        feed(wire,JSONObject().put("t","welcome").put("id","00112233aabbccdd").put("proof",SeatWire.hmac(token,"server|$client|$server")))
        assertEquals(SeatWire.State.Ready,wire.state)
        assertEquals("00112233aabbccdd",wire.id)
        assertEquals("AG7EW",wire.deskCall)
        assertEquals("",wire.snapshotJson())
        feed(wire,JSONObject().put("t","snap").put("rev",1).put("whole",true)
            .put("snapshot",JSONObject().put("ready",true).put("peer","").put("broadcast",org.json.JSONArray())))
        assertEquals(1L,wire.rev)
        assertTrue(JSONObject(wire.snapshotJson()).getBoolean("ready"))
        feed(wire,JSONObject().put("t","snap").put("rev",2).put("base",1).put("changed",JSONObject().put("peer","W1AW")))
        assertEquals("W1AW",JSONObject(wire.snapshotJson()).getString("peer"))
        assertTrue(JSONObject(wire.snapshotJson()).getBoolean("ready"))
        // A part that doesn't follow on asks for the whole again.
        feed(wire,JSONObject().put("t","snap").put("rev",9).put("base",7).put("changed",JSONObject().put("peer","K1ABC")))
        assertEquals("resync",lines(wire).single().getString("t"))
        assertEquals("W1AW",JSONObject(wire.snapshotJson()).getString("peer"))

        // An action and its answer.
        val act=wire.act("broadcast","hello")
        val sent=lines(wire).single()
        assertEquals("act",sent.getString("t"));assertEquals("hello",sent.getString("value"))
        assertNull(wire.take(act))
        feed(wire,JSONObject().put("t","done").put("id",act).put("ok",false).put("error","Unknown action"))
        val done=wire.take(act)
        assertNotNull(done);assertEquals("Unknown action",done!!.error)

        // Bytes in chunks, and an upload in chunks.
        val picture=ByteArray(70_000) { (it*7).toByte() }
        val get=wire.get("p:/home/op/shack.j2k")
        assertEquals("p:/home/op/shack.j2k",lines(wire).single().getString("key"))
        val b64=Base64.getEncoder()
        feed(wire,JSONObject().put("t","bytes").put("id",get).put("total",picture.size).put("from",0).put("data",b64.encodeToString(picture.copyOfRange(0,49152))).put("last",false),
            JSONObject().put("t","bytes").put("id",get).put("total",picture.size).put("from",49152).put("data",b64.encodeToString(picture.copyOfRange(49152,picture.size))).put("last",true))
        assertArrayEquals(picture,wire.take(get)!!.bytes)
        val put=wire.put("clip.sot",picture)
        val chunks=lines(wire)
        assertEquals(2,chunks.size)
        assertTrue(chunks.last().getBoolean("last"))
        assertArrayEquals(picture,Base64.getDecoder().decode(chunks[0].getString("data"))+Base64.getDecoder().decode(chunks[1].getString("data")))
        feed(wire,JSONObject().put("t","put-done").put("id",put).put("ok",true).put("path","/home/op/seat-uploads/clip.sot"))
        assertEquals("/home/op/seat-uploads/clip.sot",wire.take(put)!!.path)
    }

    @Test fun resumesWithTheToken() {
        val wire=SeatWire("Pixel","","00112233aabbccdd","ab".repeat(32))
        feed(wire,JSONObject().put("t","hello").put("seat",1).put("nonce","ff".repeat(16)))
        val resume=lines(wire).single()
        assertEquals("resume",resume.getString("t"))
        assertEquals(SeatWire.hmac("ab".repeat(32),"resume|${"ff".repeat(16)}|${resume.getString("nonce")}"),resume.getString("proof"))
        feed(wire,JSONObject().put("t","refused").put("why","Not paired").put("reason","not-paired"))
        assertEquals(SeatWire.State.Refused,wire.state)
        assertEquals("Not paired",wire.why)
        assertEquals("not-paired",wire.reason)
    }

    @Test fun refusesAnotherVersionOrAMalformedHello() {
        val newer=SeatWire("Pixel","123456","","")
        feed(newer,JSONObject().put("t","hello").put("seat",2).put("nonce","0123456789abcdef0123456789abcdef"))
        assertEquals(SeatWire.State.Refused,newer.state)
        assertEquals("version",newer.reason)
        assertTrue(lines(newer).isEmpty())
        val odd=SeatWire("Pixel","123456","","")
        feed(odd,JSONObject().put("t","hello").put("seat",1).put("nonce","NOT-HEX"))
        assertEquals("protocol",odd.reason)
        assertTrue(lines(odd).isEmpty())
    }

    @Test fun resyncsOnceUntilTheWholeComes() {
        val wire=readyWire()
        feed(wire,JSONObject().put("t","snap").put("rev",1).put("whole",true).put("snapshot",JSONObject().put("peer","W1AW")))
        feed(wire,JSONObject().put("t","snap").put("rev",5).put("base",3).put("changed",JSONObject().put("peer","K1ABC")),
            JSONObject().put("t","snap").put("rev",6).put("base",5).put("changed",JSONObject().put("peer","N0CALL")))
        assertEquals("resync",lines(wire).single().getString("t"))
        assertEquals("W1AW",JSONObject(wire.snapshotJson()).getString("peer"))
        feed(wire,JSONObject().put("t","snap").put("rev",6).put("whole",true).put("snapshot",JSONObject().put("peer","K1ABC")))
        feed(wire,JSONObject().put("t","snap").put("rev",7).put("base",6).put("changed",JSONObject().put("peer","W1AW")))
        assertEquals(7L,wire.rev)
        assertEquals("W1AW",JSONObject(wire.snapshotJson()).getString("peer"))
    }

    @Test fun letsGoOfAnswersNotWaitedFor() {
        val wire=readyWire()
        feed(wire,JSONObject().put("t","done").put("id",99).put("ok",true),
            JSONObject().put("t","put-done").put("id",100).put("ok",true).put("path","/home/op/a"))
        assertNull(wire.take(99));assertNull(wire.take(100))
        val act=wire.act("broadcast","hello");lines(wire)
        wire.cancel(act)
        feed(wire,JSONObject().put("t","done").put("id",act).put("ok",true))
        assertNull(wire.take(act))
    }

    @Test fun nothingCountsAfterARefusal() {
        val wire=readyWire()
        feed(wire,JSONObject().put("t","snap").put("rev",1).put("whole",true).put("snapshot",JSONObject().put("peer","W1AW")))
        val act=wire.act("broadcast","hello");lines(wire)
        feed(wire,JSONObject().put("t","refused").put("reason","not-paired").put("why","Not paired"),
            JSONObject().put("t","snap").put("rev",2).put("whole",true).put("snapshot",JSONObject().put("peer","K1ABC")),
            JSONObject().put("t","done").put("id",act).put("ok",true))
        assertEquals(SeatWire.State.Refused,wire.state)
        assertEquals(1L,wire.rev)
        assertNull(wire.take(act))
    }

    @Test fun badDataEndsAByteRequest() {
        val wire=readyWire()
        val get=wire.get("p:/home/op/shack.j2k");lines(wire)
        feed(wire,JSONObject().put("t","bytes").put("id",get).put("total",10).put("from",0).put("data","!!!bad!!!").put("last",false))
        val done=wire.take(get)
        assertNotNull(done);assertFalse(done!!.ok)
        assertEquals("Bad data from the computer",done.error)
        feed(wire,JSONObject().put("t","bytes").put("id",get).put("total",10).put("from",5).put("data",Base64.getEncoder().encodeToString(byteArrayOf(1,2))).put("last",true))
        assertNull(wire.take(get))
    }

    @Test fun pingsOnlyWhenQuiet() {
        val wire=readyWire(now=20_000)
        wire.tick(20_000)
        assertTrue(lines(wire).isEmpty())
        wire.tick(30_000)
        wire.act("broadcast","hello");lines(wire)
        wire.tick(30_000+SeatWire.PING_MS)
        assertTrue(lines(wire).isEmpty())
        wire.tick(30_000+SeatWire.PING_MS+1)
        assertEquals("ping",lines(wire).single().getString("t"))
    }
}
