package org.ragtime.radio

import java.io.File

/** What a step left the connection at: its status, and its error when that changed ("" clears it). */
internal data class SeatState(val status:String,val error:String?=null)

/**
 * Where the engines are, as the screen's model sees them: the one thing
 * between RadioModel and a modem. LocalSeat has them in this process with
 * TCP to Data2G; RemoteSeat sits at a desktop Ragtime on the LAN; a
 * built-in modem is the seat to come (docs/ANDROID.md). Every call is made
 * on RadioModel's one worker thread, so a seat needs no locks.
 */
internal interface Seat : AutoCloseable {
    /** Every 100 ms while a connection is wanted: move bytes, retry, report. */
    fun step(now:Long):SeatState
    /** The engines' snapshot (client::Station), or "" when there is none. */
    fun snapshotJson():String
    fun action(name:String,value:String):Boolean
    /** A picture's bytes as they stand: "s:ID", "b:ID" or "p:PATH". */
    fun pictureBytes(source:String):ByteArray
    /** A finished file's bytes, by the path the snapshot gave (to play or save it). */
    fun fileBytes(path:String):ByteArray
    /** The engines are on another computer: paths in the snapshot are its own. */
    val remote:Boolean get()=false
    /**
     * Closing the sockets does not end the modem's ARQ link: leave the
     * ragchew while the command port is still open, as the desktop does on
     * quit, so the next Connect can call again. Never on a broken transport.
     */
    fun releaseSession()
    /** Drop the connection, keeping the engines and their history. */
    fun disconnect()
}

/** The engines here, over HostTransport's three TCP streams to a Data2G modem. */
internal class LocalSeat(private val link:HostSettings,call:String,locator:String,directory:File) : Seat {
    private val engine=Engine(call,locator,directory.absolutePath)
    private var transport:HostTransport?=null
    private var retryAt=0L
    private var failures=0
    private var status="Connecting"
    override fun step(now:Long):SeatState {
        var error:String?=null
        if(transport==null && now>=retryAt) {
            try { status="Connecting";transport=HostTransport(link,engine) }
            catch(e:Exception) { error=retry(e.message ?: "Could not reach host") }
        }
        try {
            transport?.step()
            if(transport?.ready==true&&status!="Connected") { status="Connected";failures=0;error="" }
        } catch(e:Exception) { disconnect();error=retry(e.message ?: "Host disconnected") }
        if(transport==null && retryAt>now)status="Reconnecting in ${((retryAt-now+999)/1000).coerceAtLeast(1)} s"
        return SeatState(status,error)
    }
    private fun retry(reason:String):String {
        failures++
        val seconds=listOf(2,4,8,15,30)[(failures-1).coerceAtMost(4)]
        retryAt=System.currentTimeMillis()+seconds*1000
        return reason
    }
    override fun snapshotJson()=engine.invoke(30).toString(Charsets.UTF_8)
    override fun action(name:String,value:String)=engine.action(name,value)
    override fun pictureBytes(source:String)=engine.pictureBytes(source)
    override fun fileBytes(path:String)=File(path).readBytes()
    override fun releaseSession() {
        val open=transport ?: return
        runCatching { engine.action("abort");open.flush() }
    }
    override fun disconnect() {
        try { transport?.close() } finally { transport=null;engine.invoke(1) }
    }
    override fun close() {
        try { if(transport!=null)disconnect() } finally { engine.close() }
    }
}
