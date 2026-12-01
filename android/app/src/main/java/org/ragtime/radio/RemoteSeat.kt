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
 */
internal class RemoteSeat(private val address:String,private val port:Int,private var code:String,
                          private var id:String,private var token:String,private val phoneName:String,
                          private val paired:(String,String)->Unit) : Seat {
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
    private var status="Connecting to the computer"
    /** The desktop's callsign, once seated. */
    var deskCall=""; private set
    override val remote get()=true

    override fun step(now:Long):SeatState {
        var error:String?=null
        if(refused.isNotEmpty())return SeatState("Not seated",null)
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
                        refused=w.why
                        // A desktop that has forgotten us wants a code again.
                        if(w.why=="Not paired"||code.isNotEmpty()) { id="";token="";paired("","") }
                        drop();return SeatState("Not seated",w.why+(if(w.why=="Not paired")": pair again with the code in Ragtime's Phones window" else ""))
                    }
                    else -> if(now>startedAt+10_000)throw IOException("No answer from the computer at $address")
                }
                if(w.dead(now))throw IOException("The computer stopped answering")
            }
        } catch(e:Exception) { drop();error=retry(e.message ?: "The computer closed the connection") }
        if(channel==null&&retryAt>now)status="Reconnecting in ${((retryAt-now+999)/1000).coerceAtLeast(1)} s"
        return SeatState(status,error)
    }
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
    /** Bytes in and out, waiting up to timeout ms for some to come. */
    private fun pump(timeout:Long) {
        val c=channel ?: return
        val s=selector ?: return
        val w=wire ?: return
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
            if(n<0)throw IOException("The computer closed the connection")
            if(n==0)break
            w.receive(buffer.array(),n,System.currentTimeMillis())
        }
        w.tick(System.currentTimeMillis())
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
    private fun drop() {
        runCatching { channel?.close() };runCatching { selector?.close() }
        channel=null;selector=null;wire=null;connected=false;pending.clear()
        if(status.startsWith("Connected"))status="Connecting to the computer"
    }
    /** Waits on the worker for a request's answer, the link kept moving meanwhile. */
    private fun await(id:Long,timeoutMs:Long):SeatWire.Done {
        val until=System.currentTimeMillis()+timeoutMs
        while(System.currentTimeMillis()<until) {
            val w=wire ?: throw IOException("Not connected to the computer")
            w.take(id)?.let { return it }
            try { pump(50) } catch(e:Exception) { drop();throw IOException(e.message ?: "The computer closed the connection") }
        }
        throw IOException("The computer did not answer in time")
    }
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
