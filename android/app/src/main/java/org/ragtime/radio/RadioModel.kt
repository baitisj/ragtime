package org.ragtime.radio

import android.app.Application
import android.graphics.Bitmap
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.lifecycle.AndroidViewModel
import org.json.JSONObject
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

internal data class ChatRow(val id: Long, val from: String, val text: String, val to: String, val ours: Boolean, val time: Long, val state: String, val kind: Int,
    val past: Boolean = false,
    // A file's row: its key while the file engines have it, its path once saved, and whether it is an inline picture or a voice clip.
    val file: String = "", val path: String = "", val picture: Boolean = false, val voice: Boolean = false) {
    /** Where an inline picture's bytes are, for RadioModel.wantPicture; empty if this is no picture. */
    val pictureSource: String get() = if(!picture) "" else if(file.isNotEmpty()) file else if(path.isNotEmpty()) "p:$path" else ""
}
/** A station in Settings > Voice actors: its actor once cast, and whether the operator picked it. */
internal data class CastRow(val call: String, val actor: Actor?, val pinned: Boolean, val sound: String)
internal data class StationRow(val call: String, val where: String, val status: String, val heard: String, val snr: String)
internal data class TransferRow(val key:String,val via:String,val name:String,val peer:String,val state:String,val path:String,
    val size:Long,val done:Long,val time:Long,val ours:Boolean,val live:Boolean,val checked:Boolean,
    val receive:Boolean,val decline:Boolean,val cancel:Boolean,val resume:Boolean,val forget:Boolean,val error:String,
    val picture:Boolean=false,val voice:Boolean=false) {
    val pictureSource: String get() = if(!picture) "" else if(live&&(key.startsWith("s:")||key.startsWith("b:"))) key else if(path.isNotEmpty()) "p:$path" else ""
    /**
     * The state as the phone says it. A file of ours on D2G that has all gone stays open for a
     * while for stations to ask for pieces they missed; the engines call that "Repairing", which
     * reads like a fault when it is the good ending.
     */
    val shownState: String get() = if(via=="Broadcast"&&ours&&state.startsWith("Repairing")) {
        val rest=state.removePrefix("Repairing").trimStart(',',' ')
        when {
            rest.isEmpty()||rest.startsWith("no requests") -> "Sent. Open for repair requests: none so far"
            else -> "Sent. Open for repair requests: $rest"
        }
    } else state
}
internal data class RadioSnapshot(
    val connection: String = "Disconnected", val error: String = "", val ready: Boolean = false,
    val ptt: Boolean = false, val busy: Boolean = false, val paused: Boolean = false, val narrow: Boolean = false,
    val dataUp: Boolean = false, val mode: String = "", val channel: String = "", val peer: String = "",
    val active: Boolean = false, val phase: Int = 0, val incoming: Boolean = false, val sessionStatus: String = "",
    val broadcast: List<ChatRow> = emptyList(), val session: List<ChatRow> = emptyList(), val stations: List<StationRow> = emptyList(),
    val files:List<TransferRow> = emptyList(),
    val gear: GearState = GearState(),
    val rig: RigState? = null
) {
    companion object {
        fun parse(text: String): RadioSnapshot {
            val j = JSONObject(text)
            fun rows(name: String): List<ChatRow> {
                val array = j.getJSONArray(name)
                return (0 until array.length()).map { i -> array.getJSONObject(i).let {
                    ChatRow(it.getLong("id"),it.getString("from"),it.getString("text"),it.optString("to"),it.getBoolean("ours"),it.getLong("time"),it.getString("state"),it.getInt("kind"),it.optBoolean("past"),
                        it.optString("file"),it.optString("path"),it.optBoolean("picture"),it.optBoolean("voice"))
                } }
            }
            val stations = j.getJSONArray("stations")
            val files=j.optJSONArray("files")
            return RadioSnapshot(ready=j.getBoolean("ready"),ptt=j.getBoolean("ptt"),busy=j.getBoolean("busy"),paused=j.getBoolean("paused"),narrow=j.getBoolean("narrow"),dataUp=j.getBoolean("dataUp"),mode=j.getString("mode"),channel=j.getString("channel"),peer=j.getString("peer"),active=j.getBoolean("active"),phase=j.getInt("phase"),incoming=j.optBoolean("incoming"),sessionStatus=j.getString("sessionStatus"),broadcast=rows("broadcast"),session=rows("session"),stations=(0 until stations.length()).map { i -> stations.getJSONObject(i).let { StationRow(it.getString("call"),it.getString("where"),it.getString("status"),it.getString("heard"),it.getString("snr")) } },
                files=if(files==null)emptyList() else (0 until files.length()).map { i->files.getJSONObject(i).let {
                    TransferRow(it.getString("key"),it.getString("via"),it.getString("name"),it.getString("peer"),it.getString("state"),it.getString("path"),
                        it.getLong("size"),it.getLong("done"),it.getLong("time"),it.getBoolean("ours"),it.getBoolean("live"),it.getBoolean("checked"),
                        it.getBoolean("receive"),it.getBoolean("decline"),it.getBoolean("cancel"),it.getBoolean("resume"),it.getBoolean("forget"),it.getString("error"),
                        it.optBoolean("picture"),it.optBoolean("voice"))
                } },
                gear=GearState.parse(j.optJSONObject("gear")),rig=RigState.parse(j.optJSONObject("rig")))
        }
    }
}

internal class RadioModel(application: Application) : AndroidViewModel(application) {
    companion object { private const val MAX_PICTURES=24; const val DRAFT_VOICE="\u0000draft"; private const val FIT_POLL_MS=500L }
    private val preferences = application.getSharedPreferences("radio", 0)
    var settings by mutableStateOf(HostSettings(preferences.getString("host", "")!!, preferences.getString("call", "")!!, preferences.getString("locator", "")!!, preferences.getInt("kiss",8100),preferences.getInt("command",8300),preferences.getBoolean("demo",false),
        preferences.getBoolean("desk",false),preferences.getString("deskHost","")!!,preferences.getInt("deskPort",SeatWire.DEFAULT_PORT)))
        private set
    // The desktop seat: the token for each computer paired with, kept here
    // (the app's own storage) and never sent; the code is never kept.
    private fun deskKey(host:String,port:Int)="seat:${host.lowercase(Locale.ROOT)}:$port"
    /** Whether this phone is paired with the computer at host and port. */
    fun deskPaired(host:String,port:Int)=preferences.getString(deskKey(host.trim(),port),"")!!.contains(' ')
    /** Forgets the pairing: the next Connect needs the computer's code. */
    fun forgetDesk(host:String,port:Int) { preferences.edit().remove(deskKey(host.trim(),port)).apply() }
    /** A notification was tapped: the view it asks for, until the screen has gone there. */
    var openRequest by mutableStateOf<String?>(null)
    // Calls, lines addressed to the operator and file offers, told by a
    // notification while no Ragtime window is in sight.
    private val alertTracker=AlertTracker()
    private val alerts by lazy { AlertNotifier(application) }
    @Volatile private var visible=false
    fun shown(inSight:Boolean) { visible=inSight;if(inSight) { alerts.clear();FitService.seen(getApplication()) } }
    /** Settings > Notify me of calls and messages. On unless the operator says otherwise. */
    var alertsOn by mutableStateOf(preferences.getBoolean("alerts",true))
        private set
    @Volatile private var alerting=preferences.getBoolean("alerts",true)
    fun setAlerts(on:Boolean) {
        alertsOn=on;alerting=on
        preferences.edit().putBoolean("alerts",on).apply()
        if(!on)alerts.clear()
    }
    // Reading the net aloud, each station in a voice of its own (Speech.kt, Speaker.kt).
    var readMode by mutableStateOf(ReadMode.of(preferences.getString("read",null)))
        private set
    @Volatile private var reading=readMode
    /** Callsigns read in the phonetic alphabet. */
    var phonetics by mutableStateOf(preferences.getBoolean("phonetics",false))
        private set
    @Volatile private var spelling=phonetics
    /** Something is being read aloud: the top bar offers Hush. */
    var speaking by mutableStateOf(false)
        private set
    private val readAloud=ReadAloud()
    @Volatile private var speakerMade=false
    private val speaker by lazy {
        speakerMade=true
        Speaker(application,File(application.filesDir,"cast.json")).also { it.onSpeaking={ on->main.post { speaking=on } } }
    }
    fun chooseReadMode(mode:ReadMode) {
        readMode=mode;reading=mode
        preferences.edit().putString("read",mode.name).apply()
        if(mode==ReadMode.Off)hush() else speaker.start()
    }
    fun choosePhonetics(on:Boolean) { phonetics=on;spelling=on;preferences.edit().putBoolean("phonetics",on).apply() }
    fun hush() { if(speakerMade)speaker.hush() }
    /** Why nothing can be read aloud, or empty. */
    val speechProblem: String get() = if(speakerMade)speaker.problem else ""
    /** The stations with actors, and these calls besides, for Settings > Voice actors. */
    fun castRows(calls:List<String>):List<CastRow> {
        val roles=speaker.cast.roles()
        return (roles.keys+calls.map { it.uppercase() }).filter { it.isNotEmpty() }.distinct().sorted().map { call->
            val role=roles[call]
            CastRow(call,role?.actor,role?.pinned==true,role?.let { speaker.describe(it.actor) } ?: "Not cast yet")
        }
    }
    /** "This is K C 2 G" in the station's actor's voice, casting it if it has none. */
    fun hearActor(call:String) { speaker.start();speaker.preview(call,speaker.cast.actorFor(call,System.currentTimeMillis()),spelling) }
    /** The next actor in the pool, picked for this station by the operator, and heard. */
    fun nextActor(call:String) { val actor=speaker.cast.next(call,System.currentTimeMillis());speaker.pin(call,actor);speaker.preview(call,actor,spelling) }
    /** Raggety's own words in the narrator's voice, read aloud or not: dictation's read-back. */
    fun readBack(text:String) { speaker.start();speaker.say(Utterance("",text,announce=false,narrator=true),spelling) }
    /** Describe, on a picture's long press: its sender's words about it, read aloud whatever Read aloud says (Captions). */
    fun describePicture(row:ChatRow,place:String) {
        val rows=if(place=="Broadcast")snapshot.broadcast else snapshot.session
        speaker.start();speaker.say(Captions.describe(rows,row,settings.call),spelling)
    }
    /** Lets Raggety cast the station again. */
    fun autoActor(call:String) { speaker.pin(call,null) }
    /** Demo mode is running: made-up stations on a net inside the app, no modem. */
    var demoActive by mutableStateOf(false)
        private set
    var snapshot by mutableStateOf(RadioSnapshot())
        private set
    var documentStatus by mutableStateOf("")
        private set
    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadScheduledExecutor { r -> Thread(r,"ragtime-host") }
    private val documents=Executors.newSingleThreadExecutor { r->Thread(r,"ragtime-documents") }
    // Where the engines are (Seat.kt). The worker owns it.
    @Volatile private var seat: Seat? = null
    // Where the worker connects: the settings, or demo mode's loopback ports.
    private var link = HostSettings()
    @Volatile private var stationDirectory: File? = null
    @Volatile var requested = false
        private set
    private var status = "Disconnected"
    private var error = ""
    private var lastJson = ""
    init { if(reading!=ReadMode.Off)speaker.start() }
    private val poll = worker.scheduleWithFixedDelay({ guarded { step() } },0,100,TimeUnit.MILLISECONDS)

    private fun guarded(block: () -> Unit) {
        try { block() }
        catch(e: Exception) { failed(e.message ?: "Connection failed") }
        catch(e: UnsatisfiedLinkError) { failed("Native library could not load: ${e.message}") }
    }
    private fun failed(message: String) {
        // A failing native/storage operation must not recursively fail cleanup
        // or kill the scheduled worker, leaving a stale Connected screen.
        runCatching { seat?.disconnect() }
        val wasDemo=link.demo
        stopDemo()
        error=message;status="Disconnected";requested=false
        main.post { snapshot=(if(wasDemo)RadioSnapshot() else snapshot).copy(connection="Disconnected",error=message,ready=false,active=false) }
    }
    fun connect(value: HostSettings) {
        val valid = value.validated()
        settings=valid
        RadioService.connect(getApplication(),valid)
    }
    fun startConnection(value:HostSettings) {
        val valid=value.validated();settings=valid
        requested=true
        worker.execute { guarded {
            seat?.let { it.releaseSession();it.disconnect();it.close() };seat=null;stopDemo()
            val files=getApplication<Application>().filesDir
            val directory:File
            if(valid.demo) {
                // A fresh net and a fresh log every time, apart from the
                // operator's own stations/ folders; the host and ports saved
                // for the real modem are left as they are.
                preferences.edit().putBoolean("demo",true).apply()
                val root=File(files,"demo");root.deleteRecursively()
                val ports=NativeCore.demoStart(File(root,"air").absolutePath.toByteArray(),valid.call.toByteArray())
                link=valid.copy(host=HostSettings.LOCALHOST,kiss=ports[0],command=ports[1])
                directory=File(root,"me")
                main.post { demoActive=true }
            } else if(valid.desk) {
                // Seated at a desktop Ragtime: its engines, its files. Here
                // only what goes up to it (uploads) and what comes down.
                preferences.edit().putBoolean("desk",true).putString("deskHost",valid.deskHost).putInt("deskPort",valid.deskPort).putBoolean("demo",false).apply()
                link=valid
                directory=File(files,"seat/"+valid.deskHost.replace(Regex("[^A-Za-z0-9.-]"),"_"))
            } else {
                preferences.edit().putString("host",valid.host).putString("call",valid.call).putString("locator",valid.locator).putInt("kiss",valid.kiss).putInt("command",valid.command).putBoolean("demo",false).putBoolean("desk",false).apply()
                link=valid
                directory=File(files,"stations/"+valid.call.replace('/','_'))
            }
            stationDirectory=directory
            alertTracker.reset();readAloud.reset();forgetPictures()
            seat=if(valid.desk&&!valid.demo) {
                val key=deskKey(valid.deskHost,valid.deskPort)
                val kept=preferences.getString(key,"")!!.split(' ')
                RemoteSeat(valid.deskHost,valid.deskPort,valid.code,kept.getOrElse(0) { "" },kept.getOrElse(1) { "" },
                    android.os.Build.MODEL ?: "Phone",{ id,token ->
                        if(token.isEmpty())preferences.edit().remove(key).apply() else preferences.edit().putString(key,"$id $token").apply()
                    }) { publish() } // snapshots that come while an upload waits
            } else LocalSeat(link,valid.call,valid.locator,directory)
            lastJson="";requested=true;error="";status="Connecting";publish()
        } }
    }
    /**
     * The Demo mode switch turned off: said once and it is so. The demo ends
     * if it is running, and the next Connect is to the operator's own modem.
     */
    fun demoOff() {
        val running=demoActive||settings.demo
        settings=settings.copy(demo=false)
        preferences.edit().putBoolean("demo",false).apply()
        if(running)disconnect()
    }
    private fun stopDemo() {
        // What the demo's stations said goes with the banner: none of it is
        // left on the screen to be taken for the air.
        if(link.demo) { runCatching { seat?.close() };seat=null;link=HostSettings();stationDirectory=null;lastJson="";forgetPictures() }
        runCatching { NativeCore.demoStop() }
        main.post { demoActive=false }
    }
    fun disconnect() { worker.execute { guarded { requested=false;seat?.let { it.releaseSession();it.disconnect() };stopDemo();status="Disconnected";error="";publish() } } }
    fun connectionFailed(message:String) { worker.execute { failed(message) } }
    fun action(name: String, value: String = "", completed: (Boolean) -> Unit = {}) {
        worker.execute {
            val ok=try { seat?.action(name,value) ?: false } catch(e:Exception) { error=e.message ?: "Could not complete action";false }
            if(ok)error="" else if(error.isEmpty())error="Action unavailable: check the host connection and session state"
            guarded { publish() };main.post { completed(ok) }
        }
    }
    fun importFile(uri:Uri,target:String,station:String) {
        documentStatus="Preparing file…"
        documents.execute {
            var imported:File?=null
            try {
                val base=stationDirectory ?: File(getApplication<Application>().filesDir,"stations/"+station.replace('/','_'))
                val file=Documents.import(getApplication(),uri,base)
                imported=file
                main.post {
                    if(settings.call!=station) { file.delete();documentStatus="Station changed; choose the file again" }
                    else action(if(target.isEmpty())"file-broadcast" else "file-offer",if(target.isEmpty())file.absolutePath else "$target\u0000${file.absolutePath}") { ok->
                        documentStatus=if(ok)"Queued ${file.name}" else "File was not queued"
                        if(!ok)file.delete()
                    }
                }
            } catch(e:Exception) { imported?.delete();main.post { documentStatus=e.message ?: "Could not read file" } }
        }
    }
    fun exportFile(path:String,name:String,uri:Uri) {
        documentStatus="Saving $name…"
        // A file on the computer comes down first, over the seat.
        if(seat?.remote==true) { worker.execute {
            val bytes=try { seat?.fileBytes(path) } catch(e:Exception) { main.post { documentStatus=e.message ?: "Could not fetch $name" };null }
            if(bytes!=null)documents.execute {
                try {
                    getApplication<Application>().contentResolver.openOutputStream(uri,"w")?.use { it.write(bytes) } ?: error("Could not open the selected destination")
                    main.post { documentStatus="Saved $name" }
                } catch(e:Exception) { main.post { documentStatus=e.message ?: "Could not save file" } }
            }
        };return }
        documents.execute {
            try {
                Documents.export(getApplication(),File(path),uri)
                main.post { documentStatus="Saved $name" }
            } catch(e:Exception) { main.post { documentStatus=e.message ?: "Could not save file" } }
        }
    }

    // Inline pictures. A picture's bytes are fetched on the worker, which
    // owns the seat, and decoded on a thread of their own: a Cool-chic
    // picture takes seconds, and the link must not wait for it.
    /** Decoded pictures by source: "s:ID" and "b:ID" while they move, "p:PATH" once saved. */
    val pictures = mutableStateMapOf<String, ImageBitmap>()
    private val pictureOrder = ArrayDeque<String>()
    private val pictureShown = HashMap<String, Long>()
    private val pictureWanted = HashMap<String, Long>()
    private val pictureBusy = HashSet<String>()
    private val pictureThread = Executors.newSingleThreadExecutor { r->Thread(r,"ragtime-pictures") }
    /** stamp: anything that changes when more of the picture has come, so it is decoded again then. Main thread. */
    fun wantPicture(source:String,stamp:Long) {
        if(source.isEmpty())return
        pictureWanted[source]=stamp
        if(pictureShown[source]==stamp||source in pictureBusy)return
        pictureBusy+=source
        worker.execute {
            val bytes=runCatching { seat?.pictureBytes(source) }.getOrNull() ?: ByteArray(0)
            pictureThread.execute {
                val bitmap=runCatching { Pictures.decode(bytes) }.getOrNull()
                main.post {
                    pictureBusy-=source;pictureShown[source]=stamp
                    if(bitmap!=null) {
                        if(source !in pictures) { pictureOrder.addLast(source);while(pictureOrder.size>MAX_PICTURES)pictures.remove(pictureOrder.removeFirst()) }
                        pictures[source]=bitmap.asImageBitmap()
                    }
                    // More came while this was decoding: show that too.
                    val latest=pictureWanted[source]
                    if(latest!=null&&latest!=stamp)wantPicture(source,latest)
                }
            }
        }
    }
    private fun forgetPictures() { main.post { pictures.clear();pictureOrder.clear();pictureShown.clear();pictureWanted.clear() } }

    /** The picture being made ready to send (PictureSheet), or none. */
    var pictureDraft by mutableStateOf<PictureDraft?>(null)
        private set
    // The picture as picked or taken, and the crop of it the sheet shows.
    private var draftWhole:ByteArray?=null
    private var draftWholeWidth=0
    private var draftWholeHeight=0
    private val draftCrops=HashMap<Int,IntArray>()
    private var draftPixels:ByteArray?=null
    private var draftWidth=0
    private var draftHeight=0
    private var draftCoded:ByteArray?=null
    private var draftSerial=0
    /** A picture the operator picked: read by Android, shrunk and coded by the engines' own codec. */
    fun pickPicture(uri:Uri,target:String,station:String) {
        stopFit()
        pictureDraft=PictureDraft(target,station,"picture.j2k")
        draftWhole=null;draftPixels=null;draftCoded=null
        val serial=++draftSerial
        documents.execute {
            try {
                val app=getApplication<Application>()
                val bitmap=Pictures.read(app,uri)
                val name=Pictures.sentName(app,uri)
                val rgba=Pictures.pixels(bitmap)
                main.post { if(serial==draftSerial)drafted(rgba,bitmap.width,bitmap.height,name) }
            } catch(e:Throwable) { main.post { if(serial==draftSerial)pictureDraft=pictureDraft?.copy(busy=false,error=e.message ?: "Could not read the picture") } }
        }
    }
    /** A picture already in hand, with no picker: the camera's still. */
    fun pictureFrom(bitmap:Bitmap,name:String,target:String,station:String) {
        stopFit()
        pictureDraft=PictureDraft(target,station,Pictures.sentName(name))
        draftSerial++
        drafted(Pictures.pixels(Pictures.opaque(bitmap)),bitmap.width,bitmap.height,Pictures.sentName(name))
    }
    private fun drafted(rgba:ByteArray,width:Int,height:Int,name:String) {
        draftWhole=rgba;draftWholeWidth=width;draftWholeHeight=height;draftCrops.clear()
        draftPixels=rgba;draftWidth=width;draftHeight=height
        pictureDraft=pictureDraft?.copy(name=name,crop=Pictures.CROP_WHOLE)
        codeDraft()
    }
    fun pictureOptions(side:Int,budget:Int) { pictureDraft=pictureDraft?.copy(side=side,budget=budget);codeDraft() }
    /** The sheet's crops, each one tap: Whole, Square (slid to the busiest part) or Subject. */
    fun chooseCrop(mode:Int) {
        val draft=pictureDraft ?: return
        val whole=draftWhole ?: return
        if(draft.crop==mode)return
        stopFit()
        val width=draftWholeWidth;val height=draftWholeHeight
        val serial=++draftSerial
        pictureDraft=draft.copy(crop=mode,busy=true,error="",stopped=false)
        val known=draftCrops[mode]
        documents.execute {
            try {
                val rect=known ?: if(mode==Pictures.CROP_WHOLE)intArrayOf(0,0,width,height) else NativeCore.cropPicture(whole,width,height,mode)
                val cut=Pictures.cut(whole,width,rect)
                main.post { if(serial==draftSerial) {
                    draftCrops[mode]=rect
                    draftPixels=cut;draftWidth=rect[2];draftHeight=rect[3]
                    codeDraft()
                } }
            } catch(e:Throwable) { main.post { if(serial==draftSerial)pictureDraft=pictureDraft?.copy(busy=false,error=e.message ?: "The picture could not be cropped") } }
        }
    }
    /** JPEG 2000 (the default, coded at once) or Cool-chic (fitted, minutes of work, at 320 px by default). */
    fun chooseCodec(codec:PictureCodec) {
        val draft=pictureDraft ?: return
        if(draft.codec==codec)return
        pictureDraft=draft.copy(codec=codec,side=codec.side,name=Pictures.withCodec(draft.name,codec),stopped=false)
        codeDraft()
    }
    private fun codeDraft() {
        stopFit()
        val draft=pictureDraft ?: return
        val rgba=draftPixels ?: return
        val serial=++draftSerial
        val width=draftWidth;val height=draftHeight
        draftCoded=null
        if(draft.codec==PictureCodec.CoolChic) { startFit(draft,rgba,width,height,serial);return }
        pictureDraft=draft.copy(busy=true,error="",stopped=false)
        documents.execute {
            try {
                val coded=NativeCore.encodePicture(rgba,width,height,draft.side,draft.budget*1024)
                // Shown as the far end will see it: decoded from the very bytes that go.
                val preview=Pictures.decode(coded)?.asImageBitmap()
                main.post { if(serial==draftSerial) {
                    draftCoded=coded
                    pictureDraft=pictureDraft?.copy(preview=preview,bytes=coded.size,busy=false,error=if(preview==null)"There is too little in this picture to send it" else "")
                } }
            } catch(e:Throwable) { main.post { if(serial==draftSerial)pictureDraft=pictureDraft?.copy(busy=false,error=e.message ?: "The picture could not be coded") } }
        }
    }

    // A Cool-chic fit: minutes of CPU on its own native thread, while
    // FitService keeps the phone awake and shows how far it has got. The
    // sheet's preview is the picture as the fit has it, as the desktop's is.
    private var fitId=0L
    private var fitStarted=0L
    private val fitPoll=object:Runnable { override fun run() { pollFit() } }
    private fun startFit(draft:PictureDraft,rgba:ByteArray,width:Int,height:Int,serial:Int) {
        pictureDraft=draft.copy(busy=true,error="",stopped=false,fit=0.0,fitLeft="",bytes=0)
        documents.execute {
            try {
                val id=NativeCore.fitStart(rgba,width,height,draft.side,draft.budget*1024)
                main.post {
                    if(serial!=draftSerial||pictureDraft==null) { documents.execute { NativeCore.fitClose(id) };return@post }
                    fitId=id;fitStarted=SystemClock.elapsedRealtime()
                    FitService.start(getApplication())
                    main.postDelayed(fitPoll,FIT_POLL_MS)
                }
            } catch(e:Throwable) { main.post { if(serial==draftSerial)pictureDraft=pictureDraft?.copy(busy=false,fit=-1.0,error=e.message ?: "Cool-chic could not start") } }
        }
    }
    private fun pollFit() {
        val id=fitId
        if(id==0L)return
        val draft=pictureDraft ?: return
        val done=runCatching { NativeCore.fitDone(id) }.getOrDefault(0.0)
        val shown=runCatching { NativeCore.fitPreview(id) }.getOrNull()?.let { Pictures.unpack(it)?.asImageBitmap() }
        val elapsed=(SystemClock.elapsedRealtime()-fitStarted)/1000.0
        val left=if(done>0.03&&elapsed>5.0)Pictures.secondsWords(elapsed*(1.0-done)/done) else ""
        pictureDraft=draft.copy(fit=done,fitLeft=left,preview=shown ?: draft.preview)
        if(!runCatching { NativeCore.fitFinished(id) }.getOrDefault(true)) { main.postDelayed(fitPoll,FIT_POLL_MS);return }
        fitId=0L
        val serial=draftSerial
        val seconds=elapsed
        documents.execute {
            val made=runCatching { NativeCore.fitResult(id) }
            runCatching { NativeCore.fitClose(id) }
            // Shown as the far end will see it: decoded from the very bytes that go.
            val preview=made.getOrNull()?.let { Pictures.decode(it)?.asImageBitmap() }
            main.post { if(serial==draftSerial) {
                val stream=made.getOrNull()
                if(stream!=null&&stream.isNotEmpty()&&preview!=null) {
                    draftCoded=stream
                    pictureDraft=pictureDraft?.copy(preview=preview,bytes=stream.size,busy=false,fit=-1.0,fitLeft="",fitSeconds=seconds,error="")
                    if(!visible)FitService.finished(getApplication())
                } else {
                    val why=made.exceptionOrNull()?.message ?: "Cool-chic could not fit the picture"
                    pictureDraft=pictureDraft?.copy(busy=false,fit=-1.0,fitLeft="",stopped=why=="cancelled",error=if(why=="cancelled")"" else why)
                }
            } }
        }
    }
    /** Stops a fit under way; the sheet stays, saying so, with Fit again. */
    fun stopFit() {
        main.removeCallbacks(fitPoll)
        val id=fitId
        if(id==0L)return
        fitId=0L;draftSerial++
        runCatching { NativeCore.fitCancel(id) }
        // Its thread ends in a step or two; waited for off the main thread.
        documents.execute { runCatching { NativeCore.fitClose(id) } }
        pictureDraft=pictureDraft?.copy(busy=false,fit=-1.0,fitLeft="",stopped=true)
    }
    /** After Stop: the same settings, fitted again. */
    fun fitAgain() { codeDraft() }
    fun sendPicture() {
        val draft=pictureDraft ?: return
        val coded=draftCoded ?: return
        val base=stationDirectory
        if(base==null||settings.call!=draft.station) { pictureDraft=draft.copy(error="Connect before sending the picture");return }
        cancelPicture()
        documentStatus="Queuing ${draft.name}…"
        documents.execute {
            val directory=File(base,"outgoing/"+java.util.UUID.randomUUID()).apply { mkdirs() }
            val file=File(directory,draft.name)
            try {
                file.writeBytes(coded)
                main.post {
                    action(if(draft.target.isEmpty())"picture-broadcast" else "picture-offer",
                        if(draft.target.isEmpty())file.absolutePath else "${draft.target}\u0000${file.absolutePath}") { ok->
                        documentStatus=if(ok)"Queued ${draft.name}" else "The picture was not queued"
                        if(!ok)directory.deleteRecursively()
                    }
                }
            } catch(e:Exception) { directory.deleteRecursively();main.post { documentStatus=e.message ?: "Could not queue the picture" } }
        }
    }
    fun cancelPicture() { stopFit();draftSerial++;pictureDraft=null;draftWhole=null;draftPixels=null;draftCoded=null;draftCrops.clear() }

    // Voice clips (Voice.kt): sotto through the engines' own library.
    /** Why voice can't be used here, or empty. */
    val voiceProblem:String by lazy { runCatching { String(NativeCore.voiceProblem()) }.getOrElse { it.message ?: "Voice could not be loaded" } }
    /** The rates (codecs) this phone's libsotto sends, fastest first. */
    val voiceRates:List<Int> by lazy { runCatching { NativeCore.voiceSends().toList() }.getOrDefault(emptyList()) }
    /** The clip being recorded or made ready (VoiceSheet), or none. */
    var voiceDraft by mutableStateOf<VoiceDraft?>(null)
        private set
    /** The path of the clip playing, DRAFT_VOICE for the draft, or empty. */
    var playingVoice by mutableStateOf("")
        private set
    private val voicePlayer by lazy { VoicePlayer(getApplication<Application>()) }
    private var recorder:VoiceRecorder?=null
    private var voicePcm:ShortArray?=null
    private var voicePcmRate=0
    private var voiceCoded:ByteArray?=null
    private var voiceSerial=0
    private var playSerial=0
    fun startVoice(target:String,station:String) {
        cancelVoice()
        val codec=preferences.getInt("voiceRate",2).takeIf { it in voiceRates } ?: voiceRates.firstOrNull() ?: 2
        voiceDraft=VoiceDraft(target,station,codec)
    }
    fun chooseVoiceRate(codec:Int) {
        val draft=voiceDraft ?: return
        preferences.edit().putInt("voiceRate",codec).apply()
        voiceDraft=draft.copy(codec=codec)
        codeVoice()
    }
    /** The caller has RECORD_AUDIO. */
    fun recordVoice() {
        val draft=voiceDraft ?: return
        stopVoice();hush()
        voicePcm=null;voiceCoded=null;voiceSerial++
        val r=VoiceRecorder { seconds->
            voiceDraft=voiceDraft?.copy(seconds=seconds)
            // Stopped by itself at its longest.
            if(recorder?.recording==false&&voiceDraft?.recording==true)stopRecording()
        }
        try { r.start();recorder=r;voiceDraft=draft.copy(recording=true,seconds=0.0,bytes=0,ready=false,error="") }
        catch(e:Exception) { voiceDraft=draft.copy(recording=false,error=e.message ?: "The microphone could not be opened") }
    }
    fun stopRecording() {
        val r=recorder ?: return
        recorder=null
        val pcm=r.stop()
        voicePcm=pcm;voicePcmRate=r.rate
        voiceDraft=voiceDraft?.copy(recording=false,seconds=pcm.size.toDouble()/maxOf(1,r.rate))
        codeVoice()
    }
    private fun codeVoice() {
        val draft=voiceDraft ?: return
        val pcm=voicePcm ?: return
        val rate=voicePcmRate
        val serial=++voiceSerial
        voiceCoded=null
        voiceDraft=draft.copy(busy=true,ready=false,error="")
        documents.execute {
            val result=runCatching { NativeCore.encodeVoice(pcm,rate,draft.codec) }
            main.post { if(serial==voiceSerial) {
                val coded=result.getOrNull()
                voiceCoded=coded?.takeIf { it.isNotEmpty() }
                voiceDraft=voiceDraft?.copy(busy=false,ready=voiceCoded!=null,bytes=coded?.size ?: 0,error=when {
                    coded==null -> result.exceptionOrNull()?.message ?: "The clip could not be coded"
                    coded.isEmpty() -> "Nothing but silence: there is nothing to send"
                    else -> ""
                })
            } }
        }
    }
    /** The draft as the far end will hear it: decoded from the very bytes that go. */
    fun hearDraftVoice() { voiceCoded?.let { play(DRAFT_VOICE,it) } }
    /** A clip on a card or in Files, from its file. */
    fun playVoice(path:String) {
        val serial=++playSerial
        playingVoice=path
        // Over the seat for a clip on the computer; the seat is the worker's.
        val reader=if(seat?.remote==true)worker else documents
        reader.execute {
            val coded=runCatching { if(seat?.remote==true)seat?.fileBytes(path) else File(path).readBytes() }.getOrNull()
            main.post { if(serial==playSerial) { if(coded==null) { playingVoice="";documentStatus="The voice clip could not be read" } else play(path,coded) } }
        }
    }
    private fun play(key:String,coded:ByteArray) {
        hush()
        val serial=++playSerial
        playingVoice=key
        documents.execute {
            val sound=runCatching { NativeCore.decodeVoice(coded) }.getOrNull()
            main.post { if(serial==playSerial) {
                if(sound==null||sound.isEmpty()) { playingVoice="";documentStatus=voiceProblem.ifEmpty { "This voice clip cannot be played" };return@post }
                voicePlayer.play(sound) { if(serial==playSerial)playingVoice="" }
            } }
        }
    }
    fun stopVoice() { playSerial++;playingVoice="";voicePlayer.stop() }
    fun sendVoice() {
        val draft=voiceDraft ?: return
        val coded=voiceCoded ?: return
        val base=stationDirectory
        if(base==null||settings.call!=draft.station) { voiceDraft=draft.copy(error="Connect before sending the clip");return }
        val name="voice-"+SimpleDateFormat("yyyyMMdd-HHmmss",Locale.ROOT).apply { timeZone=TimeZone.getTimeZone("UTC") }.format(Date())+".sot"
        cancelVoice()
        documentStatus="Queuing $name…"
        documents.execute {
            val directory=File(base,"outgoing/"+java.util.UUID.randomUUID()).apply { mkdirs() }
            val file=File(directory,name)
            try {
                file.writeBytes(coded)
                main.post {
                    action(if(draft.target.isEmpty())"voice-broadcast" else "voice-offer",
                        if(draft.target.isEmpty())file.absolutePath else "${draft.target}\u0000${file.absolutePath}") { ok->
                        documentStatus=if(ok)"Queued $name" else "The voice clip was not queued"
                        if(!ok)directory.deleteRecursively()
                    }
                }
            } catch(e:Exception) { directory.deleteRecursively();main.post { documentStatus=e.message ?: "Could not queue the voice clip" } }
        }
    }
    fun cancelVoice() {
        recorder?.stop();recorder=null
        if(playingVoice==DRAFT_VOICE)stopVoice()
        voiceSerial++;voiceDraft=null;voicePcm=null;voiceCoded=null
    }
    private fun step() {
        val current=seat ?: return
        if(!requested)return
        val state=current.step(System.currentTimeMillis())
        status=state.status;state.error?.let { error=it }
        // Seated at a computer, its callsign is ours: what is addressed to it
        // is addressed to us, and the screen says whose station it is.
        val desk=(current as? RemoteSeat)?.deskCall ?: ""
        if(desk.isNotEmpty()&&desk!=link.call) { link=link.copy(call=desk);main.post { settings=settings.copy(call=desk) } }
        publish()
    }
    private fun publish() {
        val json=seat?.snapshotJson() ?: ""
        val signature="$status\u0000$error\u0000$json"
        if(signature==lastJson)return
        lastJson=signature
        val value=if(json.isEmpty())RadioSnapshot() else RadioSnapshot.parse(json)
        if(json.isNotEmpty()) {
            // Told every snapshot, so that what was read in sight is not news later.
            val news=alertTracker.update(value,link.call)
            if(!visible&&alerting) for(alert in news) runCatching { alerts.post(alert,link.demo) }
            // Read in sight or not: hands-free is the point.
            val said=readAloud.update(value,link.call,reading)
            if(said.isNotEmpty())runCatching { speaker.start();for(line in said)speaker.say(line,spelling) }
        }
        val published=value.copy(connection=status,error=error)
        main.post { snapshot=published }
    }
    override fun onCleared() {
        poll.cancel(false)
        worker.execute { try { seat?.let { it.releaseSession();it.disconnect() } } finally { seat?.close();seat=null;stopDemo() } }
        worker.shutdown()
        documents.shutdown()
        pictureThread.shutdown()
        if(speakerMade)speaker.shutdown()
        recorder?.stop();voicePlayer.stop()
        super.onCleared()
    }
}
