package org.ragtime.radio

import java.io.ByteArrayOutputStream
import java.security.SecureRandom
import java.util.Base64
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec
import org.json.JSONObject

/**
 * The phone's end of the desktop seat's wire (core's client::Wire, and
 * docs/ANDROID.md, "The desktop seat"): one JSON object a line, the
 * desktop's snapshot coming in whole and then in parts, actions, byte
 * requests and uploads going out. Pairing proves the desktop's six-digit
 * code with HMAC-SHA256 over both ends' nonces; each end then derives the
 * token the phone keeps, and neither crosses the wire. Socket-free:
 * RemoteSeat moves the bytes.
 */
internal class SeatWire(private val name:String,private val code:String,id:String,token:String) {
    enum class State { Hello, Proving, Ready, Refused }
    class Done(val ok:Boolean,val error:String="",val path:String="",val bytes:ByteArray=ByteArray(0))

    var state=State.Hello; private set
    var why=""; private set
    var id=id; private set
    var token=token; private set
    var deskCall=""; private set
    var deskProgram=""; private set
    var rev=0L; private set
    var heardAt=0L; private set

    private val clientNonce=nonce()
    private var serverNonce=""
    private val incoming=ByteArrayOutputStream()
    private val out=ByteArrayOutputStream()
    private var sentAt=0L
    private var snapshot=JSONObject()
    private var snapshotText=""
    private var textRev=-1L
    private var nextId=1L
    private val done=HashMap<Long,Done>()
    private val getting=HashMap<Long,ByteArrayOutputStream>()

    fun receive(bytes:ByteArray,length:Int,now:Long) {
        heardAt=now
        var start=0
        for(i in 0 until length) if(bytes[i]=='\n'.code.toByte()) {
            incoming.write(bytes,start,i-start)
            val text=incoming.toString(Charsets.UTF_8.name()).trimEnd('\r')
            incoming.reset()
            line(text)
            start=i+1
        }
        incoming.write(bytes,start,length-start)
        if(incoming.size()>MAX_LINE) { incoming.reset();state=State.Refused;why="The computer sent a line too long to read" }
    }
    fun output():ByteArray { val bytes=out.toByteArray();out.reset();return bytes }
    fun tick(now:Long) {
        if(state==State.Ready&&now>sentAt+PING_MS) { sentAt=now;send(JSONObject().put("t","ping")) }
    }
    fun dead(now:Long)=heardAt!=0L&&now>heardAt+DEAD_MS

    /** The snapshot as it stands, or "" before the first. */
    fun snapshotJson():String {
        if(rev==0L)return ""
        if(textRev!=rev) { snapshotText=snapshot.toString();textRev=rev }
        return snapshotText
    }

    fun act(name:String,value:String):Long {
        val id=nextId++
        send(JSONObject().put("t","act").put("id",id).put("name",name).put("value",value))
        return id
    }
    fun get(key:String):Long {
        val id=nextId++
        send(JSONObject().put("t","get").put("id",id).put("key",key).put("from",0))
        return id
    }
    fun put(name:String,bytes:ByteArray):Long {
        val id=nextId++
        var from=0
        do {
            val count=minOf(CHUNK,bytes.size-from)
            send(JSONObject().put("t","put").put("id",id).put("name",name).put("size",bytes.size).put("from",from)
                .put("data",Base64.getEncoder().encodeToString(bytes.copyOfRange(from,from+count))).put("last",from+count>=bytes.size))
            from+=count
        } while(from<bytes.size)
        return id
    }
    fun take(id:Long):Done?=done.remove(id)
    fun bye() { send(JSONObject().put("t","bye")) }

    private fun send(message:JSONObject) { out.write((message.toString()+"\n").toByteArray(Charsets.UTF_8)) }

    private fun line(text:String) {
        val message=runCatching { JSONObject(text) }.getOrNull() ?: return
        when(message.optString("t")) {
            "hello" -> if(state==State.Hello) {
                serverNonce=message.optString("nonce")
                deskCall=message.optString("call");deskProgram=message.optString("program")
                val prove=JSONObject().put("nonce",clientNonce)
                if(code.isNotEmpty()) {
                    token=hmac(code,"token|$serverNonce|$clientNonce")
                    prove.put("t","pair").put("name",name).put("proof",hmac(code,"pair|$serverNonce|$clientNonce"))
                } else prove.put("t","resume").put("id",id).put("proof",hmac(token,"resume|$serverNonce|$clientNonce"))
                send(prove)
                state=State.Proving
            }
            "welcome" -> if(state==State.Proving) {
                if(message.optString("proof")!=hmac(token,"server|$clientNonce|$serverNonce")) {
                    state=State.Refused;why="The computer did not prove it knows the code"
                } else { id=message.optString("id");state=State.Ready }
            }
            "refused" -> { state=State.Refused;why=message.optString("why");if(code.isNotEmpty())token="" }
            "ping" -> send(JSONObject().put("t","pong"))
            "snap" -> if(state==State.Ready) {
                val number=message.optLong("rev")
                if(message.optBoolean("whole")) {
                    message.optJSONObject("snapshot")?.let { snapshot=it;rev=number }
                } else if(message.optLong("base")!=rev) send(JSONObject().put("t","resync"))
                else message.optJSONObject("changed")?.let { changed->
                    for(key in changed.keys())snapshot.put(key,changed.get(key))
                    rev=number
                }
            }
            "done","put-done" -> done[message.optLong("id")]=Done(message.optBoolean("ok"),message.optString("error"),message.optString("path"))
            "bytes" -> {
                val id=message.optLong("id")
                if(message.has("error")) { getting.remove(id);done[id]=Done(false,message.optString("error"));return }
                val chunk=runCatching { Base64.getDecoder().decode(message.optString("data")) }.getOrDefault(ByteArray(0))
                val bytes=getting.getOrPut(id) { ByteArrayOutputStream() }
                bytes.write(chunk)
                if(message.optBoolean("last")) { getting.remove(id);done[id]=Done(true,bytes=bytes.toByteArray()) }
            }
        }
    }

    companion object {
        const val DEFAULT_PORT=8340
        const val SERVICE="_ragtime._tcp"
        const val CHUNK=48*1024
        const val PING_MS=15_000L
        const val DEAD_MS=45_000L
        const val MAX_LINE=8*1024*1024
        /** HMAC-SHA256 of message under key (both as UTF-8), in lower-case hex. */
        fun hmac(key:String,message:String):String {
            val mac=Mac.getInstance("HmacSHA256")
            // An empty key is still a key to HMAC; SecretKeySpec won't take one.
            val bytes=key.toByteArray(Charsets.UTF_8)
            mac.init(SecretKeySpec(if(bytes.isEmpty())ByteArray(1) else bytes,"HmacSHA256"))
            return mac.doFinal(message.toByteArray(Charsets.UTF_8)).joinToString("") { "%02x".format(it) }
        }
        fun nonce():String { val bytes=ByteArray(16);SecureRandom().nextBytes(bytes);return bytes.joinToString("") { "%02x".format(it) } }
        /** The file a file action sends: its value, or what follows the recipient and NUL. Empty for others. */
        fun sentPath(action:String,value:String):String = when(action) {
            "file-broadcast","picture-broadcast","voice-broadcast" -> value
            "file-offer","picture-offer","voice-offer" -> value.substringAfter('\u0000',"")
            else -> ""
        }
    }
}
