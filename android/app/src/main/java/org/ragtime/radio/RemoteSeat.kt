package org.ragtime.radio

import java.io.File
import java.io.IOException
import java.net.InetSocketAddress
import java.nio.ByteBuffer
import java.nio.channels.SelectionKey
import java.nio.channels.Selector
import java.nio.channels.SocketChannel

/**
 * Seated at a desktop Ragtime on the LAN (docs/ANDROID.md, "The desktop
 * seat"): the desktop keeps the engines, data2g-host and the radio; this
 * shows its snapshot and sends actions through SeatWire. A file, picture
 * or voice clip made on the phone is uploaded first and sent from the
 * desktop's copy; a picture or file the desktop has comes back by its path.
 * code pairs (once); id and token come back after that, kept by paired.
 * waiting is called now and then while a request waits for its answer, so
 * the screen can show snapshots that come meanwhile.
 */
internal class RemoteSeat(private val address:String,private val port:Int,private var code:String,
                          private var id:String,private var token:String,private val phoneName:String,
                          private val paired:(String,String)->Unit,private val waiting:()->Unit={}) : Seat {
    private var wire:SeatWire?=null
    private var channel:SocketChannel?=null
    private var selector:Selector?=null
    private val pending=ArrayDeque<ByteBuffer>()
    private val buffer=ByteBuffer.allocate(65536)
    private var connected=false
    private var startedAt=0L
    private var retryAt=0L
    private var failures=0
    private var refused=""
    // An error a request met on the way, for the next step to report.
    private var pendingError:String?=null
    private var status="Connecting to the computer"
    /** The desktop's callsign, once seated. */
    var deskCall=""; private set
    override val remote get()=true

    override fun step(now:Long):SeatState {
        var error=pendingError;pendingError=null
        if(refused.isNotEmpty())return SeatState("Not seated",error)
        if(channel==null&&now>=retryAt) {
            try { open(now) } catch(e:Exception) { error=retry(e.message ?: "Could not reach the computer") }
        }
        try {
            pump(0)
            val w=wire
            if(w!=null) {
                when(w.state) {
                    SeatWire.State.Ready -> if(!status.startsWith("Connected")) {
                        deskCall=w.deskCall
                        if(code.isNotEmpty()) { code="";id=w.id;token=w.token;paired(id,token) }
                        status="Connected to ${w.deskCall}'s Ragtime";failures=0;error=""
                    }
                    SeatWire.State.Refused -> {
                        val why=w.why.ifEmpty { "Refused by the computer" }
                        refused=why
                        // A desktop that has forgotten us, or a pairing that failed, wants a code again.
                        if(w.reason=="not-paired"||code.isNotEmpty()) { id="";token="";code="";paired("","") }
                        drop()
                        return SeatState("Not seated",if(w.reason=="not-paired")"$why: pair again with the code in Ragtime's Phones window" else why)
                    }
                    else -> if(now>startedAt+10_000)throw IOException("No answer from the computer at $address")
                }
                if(w.dead(now))throw IOException("The computer stopped answering")
            }
        } catch(e:Exception) { drop();error=retry(e.message ?: "The computer closed the connection") }
        if(channel==null&&retryAt>now)status="Reconnecting in ${((retryAt-now+999)/1000).coerceAtLeast(1)} s"
        return SeatState(status,error)
    }
    // The caller's now in step() and this clock are the same wall clock.
    private fun retry(reason:String):String {
        failures++
        val seconds=listOf(2,4,8,15,30)[(failures-1).coerceAtMost(4)]
        retryAt=System.currentTimeMillis()+seconds*1000
        return reason
    }
    private fun open(now:Long) {
        if(code.isEmpty()&&token.isEmpty()) { refused="Not paired";throw IOException("Pair with the code in the computer's Phones window") }
        status="Connecting to the computer"
        val s=Selector.open()
        val c=SocketChannel.open()
        try {
            c.configureBlocking(false)
            c.socket().tcpNoDelay=true
            connected=c.connect(InetSocketAddress(address,port))
            c.register(s,if(connected)SelectionKey.OP_READ else SelectionKey.OP_CONNECT)
        } catch(e:Exception) { c.close();s.close();throw e }
        channel=c;selector=s;startedAt=now
        wire=SeatWire(phoneName,code,id,token)
    }
    private fun flush(c:SocketChannel,s:Selector,w:SeatWire) {
        val out=w.output()
        if(out.isNotEmpty())pending.addLast(ByteBuffer.wrap(out))
        while(pending.isNotEmpty()) {
            val head=pending.first()
            c.write(head)
            if(head.hasRemaining())break
            pending.removeFirst()
        }
        c.keyFor(s).interestOps(if(pending.isEmpty())SelectionKey.OP_READ else SelectionKey.OP_READ or SelectionKey.OP_WRITE)
    }
    /**
     * Bytes in and out, waiting up to timeout ms for some to come. A
     * refusal stops it, the socket's close after it included, so that step
     * sees the refusal rather than a dropped link to retry.
     */
    private fun pump(timeout:Long) {
        val c=channel ?: return
        val s=selector ?: return
        val w=wire ?: return
        if(w.state==SeatWire.State.Refused)return
        // What is asked goes out before the wait, not after it.
        if(connected)flush(c,s,w)
        if(timeout>0)s.select(timeout) else s.selectNow()
        s.selectedKeys().clear()
        if(!connected) {
            if(!c.finishConnect())return
            connected=true
            c.keyFor(s).interestOps(SelectionKey.OP_READ)
        }
        while(true) {
            buffer.clear()
            val n=c.read(buffer)
            if(n<0) {
                if(w.state==SeatWire.State.Refused)return
                throw IOException("The computer closed the connection")
            }
            if(n==0)break
            w.receive(buffer.array(),n,System.currentTimeMillis())
            if(w.state==SeatWire.State.Refused)return
        }
        w.tick(System.currentTimeMillis())
        flush(c,s,w)
    }
    private fun drop() {
        runCatching { channel?.close() };runCatching { selector?.close() }
        channel=null;selector=null;wire=null;connected=false;pending.clear()
        if(status.startsWith("Connected"))status="Connecting to the computer"
    }
    /**
     * Waits on the worker for a request's answer, the link kept moving
     * meanwhile. A refusal is left for step to latch; a dead link, a
     * broken one or no answer in time drops the connection, so the next
     * one starts from a whole snapshot with nothing half answered.
     */
    private fun await(id:Long,timeoutMs:Long):SeatWire.Done {
        val start=System.currentTimeMillis()
        var waitedAt=start
        while(true) {
            val w=wire ?: throw IOException("Not connected to the computer")
            w.take(id)?.let { return it }
            if(w.state==SeatWire.State.Refused)throw IOException(w.why.ifEmpty { "Refused by the computer" })
            val now=System.currentTimeMillis()
            if(w.dead(now))fail("The computer stopped answering")
            if(now>=start+timeoutMs) { w.cancel(id);fail("The computer did not answer in time") }
            if(now-waitedAt>=250) { waitedAt=now;waiting() }
            try { pump(50) } catch(e:Exception) { fail(e.message ?: "The computer closed the connection") }
        }
    }
    private fun fail(message:String):Nothing { drop();pendingError=retry(message);throw IOException(message) }
    private fun ready():SeatWire {
        val w=wire
        if(w==null||w.state!=SeatWire.State.Ready)throw IOException("Not connected to the computer")
        return w
    }

    override fun snapshotJson()=wire?.takeIf { it.state==SeatWire.State.Ready }?.snapshotJson() ?: ""
    override fun action(name:String,value:String):Boolean {
        var sent=value
        // A file of the phone's own goes up first; the desktop sends its copy.
        val path=SeatWire.sentPath(name,value)
        if(path.isNotEmpty()) {
            val file=File(path)
            if(!file.isFile)throw IllegalArgumentException("The file to send is gone")
            if(file.length()>Documents.MAX_BYTES)throw IllegalArgumentException("Files can be at most 300 KB")
            val upload=await(ready().put(file.name,file.readBytes()),60_000)
            if(!upload.ok)throw IOException(upload.error.ifEmpty { "The computer could not take the file" })
            sent=if(name.endsWith("-offer"))value.substringBefore('\u0000')+"\u0000"+upload.path else upload.path
        }
        val done=await(ready().act(name,sent),20_000)
        if(!done.ok&&done.error.isNotEmpty())throw IOException(done.error)
        return done.ok
    }
    override fun pictureBytes(source:String):ByteArray {
        val w=wire?.takeIf { it.state==SeatWire.State.Ready } ?: return ByteArray(0)
        val done=await(w.get(source),30_000)
        return if(done.ok)done.bytes else ByteArray(0)
    }
    override fun fileBytes(path:String):ByteArray {
        val done=await(ready().get("p:$path"),60_000)
        if(!done.ok)throw IOException(done.error.ifEmpty { "The computer could not send the file" })
        return done.bytes
    }
    /** The desktop's ragchew is the desktop's: the phone walking away leaves it be. */
    override fun releaseSession() {}
    override fun disconnect() {
        runCatching {
            wire?.let { it.bye();val out=it.output();channel?.write(ByteBuffer.wrap(out)) }
        }
        drop()
    }
    override fun close()=disconnect()
}
