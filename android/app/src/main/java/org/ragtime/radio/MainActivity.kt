package org.ragtime.radio

import android.os.Bundle
import android.Manifest
import android.os.Build
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.clickable
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

class MainActivity : ComponentActivity() {
    internal val radioModel by lazy { RadioRuntime.model(application) }
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            val colors = if(isSystemInDarkTheme()) darkColorScheme(primary=Color(0xffa9c8ff)) else lightColorScheme(primary=Color(0xff235ba9))
            MaterialTheme(colorScheme=colors) { RadioApp(radioModel) }
        }
        opened(intent)
    }
    // A tapped notification says where to land. singleTop: it comes here, not to a second Ragtime.
    override fun onNewIntent(intent: android.content.Intent) { super.onNewIntent(intent);setIntent(intent);opened(intent) }
    private fun opened(intent: android.content.Intent?) {
        val view=intent?.getStringExtra(AlertNotifier.EXTRA_OPEN) ?: return
        intent.removeExtra(AlertNotifier.EXTRA_OPEN)
        radioModel.openRequest=view
    }
    // In sight, the screen says it all: the alerts are for when it is not.
    override fun onStart() { super.onStart();radioModel.shown(true) }
    override fun onStop() { radioModel.shown(false);super.onStop() }
}

@OptIn(ExperimentalMaterial3Api::class,ExperimentalLayoutApi::class)
@Composable
private fun RadioApp(model: RadioModel) {
    val state=model.snapshot
    var view by rememberSaveable { mutableStateOf("Stations") }
    var thread by rememberSaveable { mutableStateOf("Broadcast") }
    var returnTo by rememberSaveable { mutableStateOf<String?>(null) }
    var broadcastDraft by rememberSaveable { mutableStateOf("") }
    var sessionDraft by rememberSaveable(state.peer) { mutableStateOf("") }
    var radio by rememberSaveable { mutableStateOf(model.settings.call.isEmpty()) }
    var picked by remember { mutableStateOf<StationRow?>(null) }
    var leave by rememberSaveable { mutableStateOf(false) }
    var manualCall by rememberSaveable { mutableStateOf(false) }
    var about by rememberSaveable { mutableStateOf(false) }
    var notice by rememberSaveable { mutableStateOf<Notice?>(null) }
    var pickTarget by rememberSaveable { mutableStateOf("") }
    var pickStation by rememberSaveable { mutableStateOf("") }
    var exportPath by rememberSaveable { mutableStateOf("") }
    var exportName by rememberSaveable { mutableStateOf("") }
    var tips by rememberSaveable { mutableStateOf(true) }
    val demo=model.demoActive
    // With the keyboard up there is room for the conversation and the entry
    // field and little else: the demo's tips step aside, or the field is
    // squeezed and the system shoves the whole page upward. The destinations
    // stay: a draft is meant to follow the operator from one view to another.
    val typing=WindowInsets.isImeVisible
    val picker=rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri:Uri?->
        if(uri!=null)model.importFile(uri,pickTarget,pickStation)
    }
    // Android's photo picker: no permission, and whatever Android can read.
    val picturePicker=rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri:Uri?->
        if(uri!=null)model.pickPicture(uri,pickTarget,pickStation)
    }
    fun pickPicture(target:String) {
        pickTarget=target;pickStation=model.settings.call
        picturePicker.launch(androidx.activity.result.PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
    }
    var attach by remember { mutableStateOf(false) }
    // The camera (Camera.kt): open while this holds where its still goes ("" for D2G).
    var camera by remember { mutableStateOf<String?>(null) }
    var gears by rememberSaveable { mutableStateOf(false) }
    val saver=rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri:Uri?->
        if(uri!=null)model.exportFile(exportPath,exportName,uri)
    }
    // Counted, so Settings looks again at what Android allows once the operator has answered.
    var asked by remember { mutableStateOf(0) }
    val notificationPermission=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { asked++ }
    fun pickFile(target:String) { pickTarget=target;pickStation=model.settings.call;picker.launch(arrayOf("*/*")) }
    fun saveFile(row:TransferRow) { exportPath=row.path;exportName=row.name;saver.launch(row.name) }
    val chat=view=="Conversations"||view=="Field desk"
    fun send(sendingThread:String) {
        val draft=if(sendingThread=="Broadcast")broadcastDraft else sessionDraft
        if(draft.isBlank())return
        model.action(if(sendingThread=="Broadcast")"broadcast" else "session",draft) { ok ->
            if(ok) { if(sendingThread=="Broadcast"&&broadcastDraft==draft)broadcastDraft="" else if(sendingThread=="Ragchew"&&sessionDraft==draft)sessionDraft="" }
        }
    }
    // Dictation into the entry line (Dictation.kt). It only fills the draft;
    // "send it", said on its own, is the operator pressing Send.
    val context=LocalContext.current
    val hasCamera=remember { context.packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_CAMERA_ANY) }
    val dictation=remember { Dictation(context) }
    DisposableEffect(Unit) { onDispose { dictation.cancel() } }
    var listening by remember { mutableStateOf(false) }
    var heardSoFar by remember { mutableStateOf("") }
    var dictationNote by remember { mutableStateOf("") }
    fun listen() {
        if(!dictation.available()) { dictationNote="This phone has no speech recogniser";return }
        model.hush()
        val into=thread
        val ready=state.ready&&(into=="Broadcast"||state.phase==2)
        listening=true;heardSoFar="";dictationNote=""
        dictation.listen(state.stations.map { it.call }+state.peer,partial={ heardSoFar=it },heard={ words,spoken->
            listening=false;heardSoFar=""
            val current=if(into=="Broadcast")broadcastDraft else sessionDraft
            when(spoken) {
                Spoken.Words -> {
                    val joined=DictationText.join(current,words)
                    if(joined.toByteArray().size>2000)dictationNote="That would make the line too long"
                    else if(into=="Broadcast")broadcastDraft=joined else sessionDraft=joined
                }
                Spoken.Scratch -> { if(into=="Broadcast")broadcastDraft="" else sessionDraft="";dictationNote="Scratched" }
                Spoken.ReadBack -> model.readBack(current.ifBlank { "Nothing to read." })
                Spoken.Send -> if(current.isBlank())model.readBack("Nothing to send.")
                    else if(!ready)model.readBack("Not sent: there is no connection.")
                    else { send(into);model.readBack("Sent.") }
            }
        },failed={ listening=false;heardSoFar="";dictationNote=it })
    }
    val microphone=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted->
        if(granted)listen() else dictationNote="Raggety needs the microphone to take dictation"
    }
    val voiceMicrophone=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted->
        if(!granted) { model.cancelVoice();dictationNote="Raggety needs the microphone to record a voice clip" }
    }
    // Asked the first time the camera is wanted, and never before.
    val cameraPermission=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted->
        if(granted)camera=pickTarget else dictationNote="Raggety needs the camera to take a picture"
    }
    fun openCamera(target:String) {
        pickTarget=target;pickStation=model.settings.call
        if(androidx.core.content.ContextCompat.checkSelfPermission(context,Manifest.permission.CAMERA)==android.content.pm.PackageManager.PERMISSION_GRANTED)camera=target
        else cameraPermission.launch(Manifest.permission.CAMERA)
    }
    // A notification's tap lands on what it was about.
    LaunchedEffect(model.openRequest) {
        when(model.openRequest) {
            "Ragchew" -> { view="Conversations";thread="Ragchew";returnTo=null;radio=false;about=false;notice=null }
            "Broadcast" -> { view="Conversations";thread="Broadcast";returnTo=null;radio=false;about=false;notice=null }
            "Files" -> { view="Files";returnTo=null;radio=false;about=false;notice=null }
        }
        model.openRequest=null
    }
    fun openSession() { returnTo=view;view="Conversations";thread="Ragchew" }
    BackHandler(enabled=returnTo!=null && !radio && picked==null) { view=returnTo!!;returnTo=null }
    Scaffold(
        modifier=Modifier.imePadding(),
        topBar={ Column {
            // Demo mode says so across the very top, status bar and all.
            if(demo) DemoBanner(onClick={radio=true})
            TopAppBar(windowInsets=if(demo)WindowInsets(0,0,0,0) else TopAppBarDefaults.windowInsets,title={Text(view)},navigationIcon={if(returnTo!=null)IconButton(onClick={view=returnTo!!;returnTo=null}){Icon(Icons.Default.ArrowBack,"Back to $returnTo")}},actions={
                // Reading aloud stops at once, and what waits to be read is dropped.
                if(model.speaking)TextButton(onClick={model.hush()},modifier=Modifier.testTag("hush")) { Text("Hush") }
                IconButton(onClick={radio=true}) { Icon(Icons.Default.Settings,"Settings") }
            })
            Surface(color=MaterialTheme.colorScheme.surfaceContainer) {
                Row(Modifier.fillMaxWidth().padding(horizontal=16.dp,vertical=8.dp),horizontalArrangement=Arrangement.SpaceBetween,verticalAlignment=Alignment.CenterVertically) {
                    Text(model.settings.call.ifEmpty { "Set up station" },style=MaterialTheme.typography.labelMedium)
                    // Always laid out, and only seen while transmitting: a badge that
                    // came and went would make the bar taller and nudge everything under it.
                    Surface(color=Color(0xffc62828),shape=MaterialTheme.shapes.small,
                        modifier=Modifier.alpha(if(state.ptt)1f else 0f).then(if(state.ptt)Modifier else Modifier.clearAndSetSemantics { })) {
                        Text("TX",color=Color.White,modifier=Modifier.padding(horizontal=10.dp,vertical=2.dp),fontWeight=FontWeight.Bold,style=MaterialTheme.typography.labelMedium)
                    }
                    Text(state.connection,style=MaterialTheme.typography.labelMedium)
                }
            }
        } },
        bottomBar={ NavigationBar {
            listOf("Stations" to Icons.Default.Person,"Conversations" to Icons.Default.Email,"Field desk" to Icons.Default.Build,"Files" to Icons.Default.Share).forEach { (name,icon) ->
                NavigationBarItem(selected=view==name,onClick={view=name;returnTo=null},icon={Icon(icon,contentDescription=null)},label={Text(name,maxLines=1,style=MaterialTheme.typography.labelSmall)})
            }
        } }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
            if(state.error.isNotEmpty()) Text(state.error,Modifier.fillMaxWidth().padding(12.dp),color=MaterialTheme.colorScheme.error,style=MaterialTheme.typography.bodySmall)
            if(demo&&tips&&!typing) DemoBubble(demoTip(state,model.settings.call),onSuggestion={ tip->
                // The suggested line goes where it belongs; the operator still presses Send.
                if(tip.thread=="Ragchew")sessionDraft=tip.suggestion else broadcastDraft=tip.suggestion
                thread=tip.thread;returnTo=null;if(!chat)view="Conversations"
            },onHide={tips=false})
            if(view=="Stations") {
                LazyColumn(Modifier.weight(1f).fillMaxWidth(),contentPadding=PaddingValues(16.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
                    if(state.active) item {
                        Surface(onClick={openSession()},color=MaterialTheme.colorScheme.primaryContainer,shape=MaterialTheme.shapes.large) {
                            Column(Modifier.fillMaxWidth().padding(16.dp)) {
                                Text("Ragchewing with ${state.peer}",fontWeight=FontWeight.Medium)
                                Text(state.sessionStatus,style=MaterialTheme.typography.bodySmall)
                            }
                        }
                    }
                    item { Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.SpaceBetween,verticalAlignment=Alignment.CenterVertically) {
                        Text("On the net",style=MaterialTheme.typography.titleMedium)
                        // A roll call asks every station to check in: it fills this list,
                        // so it is asked for here. Its row and the answers show in Broadcast.
                        Row {
                            TextButton(onClick={model.action("checkin")},enabled=state.ready) { Text("Roll call") }
                            TextButton(onClick={manualCall=true},enabled=state.ready&&state.dataUp&&!state.active) { Text("Call station") }
                        }
                    } }
                    // Not connected, the tip is also the way to Settings.
                    if(state.stations.isEmpty())item {
                        if(state.ready) Text("Stations will appear as you hear traffic on D2G.",color=MaterialTheme.colorScheme.onSurfaceVariant)
                        else Text("Connect to your Data2G host to hear stations.",color=MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier=Modifier.fillMaxWidth().clickable { radio=true })
                    }
                    items(state.stations,key={it.call}) { station ->
                        ListItem(modifier=Modifier.clickable { picked=station },headlineContent={Text(station.call)},supportingContent={Text("${station.status}\n${station.where}")},trailingContent={Column(horizontalAlignment=Alignment.End){Text(station.snr,style=MaterialTheme.typography.labelMedium);Text(station.heard,style=MaterialTheme.typography.labelSmall)}})
                    }
                }
            } else if(chat) {
                if(view=="Field desk") FieldStatus(state) { gears=true }
                Row(Modifier.fillMaxWidth().padding(horizontal=16.dp,vertical=8.dp),horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    FilterChip(selected=thread=="Broadcast",onClick={thread="Broadcast"},label={Text("Broadcast")})
                    FilterChip(selected=thread=="Ragchew",onClick={thread="Ragchew"},label={Text(if(state.active)state.peer else "Ragchew")})
                }
                state.files.filter { it.live && if(thread=="Broadcast")it.via=="Broadcast" else it.via=="Session"&&it.peer==state.peer }
                    .take(2).forEach { file->
                        AssistChip(onClick={view="Files";returnTo=null},modifier=Modifier.padding(horizontal=16.dp),
                            label={Text("${file.name} · ${file.shownState}",maxLines=1)})
                    }
                if(thread=="Ragchew") {
                    Row(Modifier.fillMaxWidth().padding(horizontal=16.dp),verticalAlignment=Alignment.CenterVertically) {
                        Text(state.sessionStatus.ifEmpty { "Choose a station to start a ragchew." },Modifier.weight(1f),style=MaterialTheme.typography.bodySmall)
                        if(state.active)TextButton(onClick={leave=true}) { Text("Leave") }
                        else TextButton(onClick={returnTo=null;view="Stations"}) { Text("Stations") }
                    }
                }
                val rows=if(thread=="Broadcast")state.broadcast else state.session
                val listState=rememberLazyListState()
                LaunchedEffect(thread,rows.lastOrNull()?.id) { if(rows.isNotEmpty())listState.scrollToItem(rows.lastIndex) }
                LazyColumn(Modifier.weight(1f).fillMaxWidth(),state=listState,contentPadding=PaddingValues(16.dp),verticalArrangement=Arrangement.spacedBy(if(view=="Field desk")8.dp else 16.dp)) {
                    if(rows.isEmpty())item { Text(if(thread=="Broadcast")"Broadcast messages will appear here. @CALL addresses a station on the public net." else "Session history appears here when you call a station.",color=MaterialTheme.colorScheme.onSurfaceVariant) }
                    items(rows,key={it.id}) { row -> MessageRow(row,thread,view=="Field desk",model,state.files) { view="Files";returnTo=null } }
                }
                val canSend=state.ready && (thread=="Broadcast"||state.phase==2)
                Row(Modifier.fillMaxWidth().padding(12.dp),verticalAlignment=Alignment.Bottom,horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    Box {
                        IconButton(enabled=state.ready&&(thread=="Broadcast"||state.phase==2),onClick={attach=true}) { Icon(Icons.Default.Add,"Attach a picture or a file") }
                        DropdownMenu(expanded=attach,onDismissRequest={attach=false}) {
                            val target=if(thread=="Broadcast")"" else state.peer
                            DropdownMenuItem(text={Text("Picture")},onClick={attach=false;pickPicture(target)})
                            if(hasCamera)DropdownMenuItem(text={Text("Camera")},onClick={attach=false;openCamera(target)},modifier=Modifier.testTag("attach-camera"))
                            DropdownMenuItem(text={Text("File")},onClick={attach=false;pickFile(target)})
                            DropdownMenuItem(text={Text("Voice clip")},onClick={
                                attach=false;model.startVoice(target,model.settings.call)
                                if(androidx.core.content.ContextCompat.checkSelfPermission(context,Manifest.permission.RECORD_AUDIO)!=android.content.pm.PackageManager.PERMISSION_GRANTED)
                                    voiceMicrophone.launch(Manifest.permission.RECORD_AUDIO)
                            })
                        }
                    }
                    OutlinedTextField(value=if(thread=="Broadcast")broadcastDraft else sessionDraft,
                        onValueChange={if(it.toByteArray().size<=2000){if(thread=="Broadcast")broadcastDraft=it else sessionDraft=it}},
                        modifier=Modifier.weight(1f),maxLines=4,label={Text(if(thread=="Broadcast")"To everyone on D2G" else "To ${state.peer.ifEmpty { "station" }}")})
                    val draft=if(thread=="Broadcast")broadcastDraft else sessionDraft
                    val mic=painterResource(R.drawable.ic_mic)
                    if(listening)FilledTonalIconButton(onClick={dictation.stop()},modifier=Modifier.testTag("dictate")) { Icon(mic,"Stop dictating") }
                    else IconButton(onClick={
                        if(androidx.core.content.ContextCompat.checkSelfPermission(context,Manifest.permission.RECORD_AUDIO)==android.content.pm.PackageManager.PERMISSION_GRANTED)listen()
                        else microphone.launch(Manifest.permission.RECORD_AUDIO)
                    },modifier=Modifier.testTag("dictate")) { Icon(mic,"Dictate") }
                    FilledIconButton(enabled=canSend&&draft.isNotBlank(),onClick={ send(thread) }) { Icon(Icons.Default.Send,"Send message") }
                }
                if(listening||dictationNote.isNotEmpty())
                    Text(if(listening)"Listening… $heardSoFar" else dictationNote,Modifier.fillMaxWidth().padding(start=16.dp,end=16.dp,bottom=8.dp),
                        style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant,maxLines=2)
            } else {
                FilesPage(model,onPick={pickFile(it)},onSave={saveFile(it)})
            }
        }
    }
    // Material's sheet falls back to its half-open stop whenever its content
    // changes height, as the Demo mode switch makes it: this form has no
    // half-open stop to fall back to.
    camera?.let { target ->
        CameraCapture(onTaken={ still -> camera=null;model.pictureFrom(still,Camera.stillName(),target,pickStation) },onClose={ camera=null })
    }
    if(radio) ModalBottomSheet(onDismissRequest={radio=false},sheetState=rememberModalBottomSheetState(skipPartiallyExpanded=true)) {
        HostControls(model,onConnected={
            radio=false;tips=true
            if(Build.VERSION.SDK_INT>=33)notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        },onAbout={radio=false;about=true},onPrivacy={notice=Notice.Privacy},asked=asked,
            onAskNotifications={ if(Build.VERSION.SDK_INT>=33)notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS) })
    }
    model.pictureDraft?.let { PictureSheet(model,it) }
    model.voiceDraft?.let { VoiceSheet(model,it) }
    if(gears) GearSheet(model) { gears=false }
    if(about) AboutRagtime(onNotice={notice=it}) { about=false }
    notice?.let { NoticeSheet(it) { notice=null } }
    if(picked!=null) {
        val station=picked!!
        ModalBottomSheet(onDismissRequest={picked=null}) {
            Column(Modifier.fillMaxWidth().padding(24.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
                Text(station.call,style=MaterialTheme.typography.headlineSmall)
                Text("${station.status}\n${station.where}\n${station.snr} · heard ${station.heard}")
                Button(enabled=state.ready&&state.dataUp&&(!state.active||state.peer==station.call),onClick={
                    if(state.active){picked=null;openSession()}
                    else model.action("call",station.call) { ok -> if(ok){picked=null;openSession()} }
                }) { Text(if(state.active&&state.peer==station.call)"Open ragchew" else "Call ${station.call}") }
                OutlinedButton(onClick={broadcastDraft="@${station.call} ";returnTo=view;view="Conversations";thread="Broadcast";picked=null}) { Text("Message on Broadcast") }
                if(state.active&&state.peer!=station.call)Text("Leave your current ragchew before calling another station.",style=MaterialTheme.typography.bodySmall)
            }
        }
    }
    if(leave) AlertDialog(onDismissRequest={leave=false},title={Text("Leave ${state.peer}?")},text={Text("Finish queued session traffic before leaving, or leave immediately.")},confirmButton={TextButton(onClick={model.action("leave");leave=false}){Text("Finish & leave")}},dismissButton={TextButton(onClick={model.action("abort");leave=false}){Text("Leave now")}})
    if(manualCall) CallDialog(onDismiss={manualCall=false},onCall={call->model.action("call",call){ok->if(ok){manualCall=false;openSession()}}})
}

@Composable
private fun FieldStatus(state: RadioSnapshot, onGear: () -> Unit) {
    Surface(color=MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.fillMaxWidth().padding(16.dp),verticalArrangement=Arrangement.spacedBy(6.dp)) {
            Text(state.mode.ifEmpty { if(state.ready)"Listening" else "Waiting for the modem" },style=MaterialTheme.typography.titleLarge)
            Text(if(state.ptt)"TX on" else state.channel.ifEmpty { "Host not ready" })
            Text("${if(state.narrow)"500 Hz modes" else "2.3 kHz modes"} · ${if(state.paused)"Sending paused" else "Sending enabled"}",style=MaterialTheme.typography.labelMedium)
            // The gear broadcasts go in, always in sight here; a tap opens the gearshift.
            GearButton(state.gear,state.ready,onGear)
            Text("Dial frequency is not available from this host connection.",style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

@Composable
private fun MessageRow(row: ChatRow, place: String, compact: Boolean, model: RadioModel, files: List<TransferRow>, onFile:()->Unit) {
    if(row.kind==2) { HorizontalDivider();return }
    val clock=remember { SimpleDateFormat("HH:mm",Locale.ROOT).apply { timeZone=TimeZone.getTimeZone("UTC") } }
    Surface(color=if(row.ours&&!compact)MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface,shape=MaterialTheme.shapes.medium) {
        Column(Modifier.fillMaxWidth().padding(if(compact)4.dp else 12.dp),verticalArrangement=Arrangement.spacedBy(4.dp)) {
            Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.SpaceBetween) {
                Text(row.from,style=MaterialTheme.typography.labelLarge)
                Text(clock.format(Date(row.time))+" UTC",style=MaterialTheme.typography.labelSmall)
            }
            Text((if(row.to.isNotEmpty())"@${row.to} " else "")+row.text)
            // An inline picture, under its line: sharper each time more of it has come.
            if(row.pictureSource.isNotEmpty()) InlinePicture(model,row.pictureSource,
                files.firstOrNull { it.key==row.file }?.done ?: 1L,"Picture from ${row.from}",maxWidth=if(compact)160 else 280,
                onDescribe={ model.describePicture(row,place) })
            // A voice clip, once its file is whole.
            if(row.voice&&row.path.isNotEmpty()) VoiceButton(model,row.path)
            if(row.kind==1)TextButton(onClick=onFile) { Text("View in Files") }
            if(row.state.isNotEmpty())Text(row.state,style=MaterialTheme.typography.labelSmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun HostControls(model: RadioModel, onConnected: () -> Unit, onAbout:()->Unit, onPrivacy:()->Unit, asked:Int, onAskNotifications:()->Unit) {
    val state=model.snapshot
    var host by rememberSaveable { mutableStateOf(model.settings.host) }
    var call by rememberSaveable { mutableStateOf(model.settings.call) }
    var locator by rememberSaveable { mutableStateOf(model.settings.locator) }
    var kiss by rememberSaveable { mutableStateOf(model.settings.kiss.toString()) }
    var command by rememberSaveable { mutableStateOf(model.settings.command.toString()) }
    // Where the engines are: Raggety's own, to a Data2G modem, or a desktop
    // Ragtime's, sitting at it over the LAN.
    var desk by rememberSaveable { mutableStateOf(model.settings.desk) }
    var deskHost by rememberSaveable { mutableStateOf(model.settings.deskHost) }
    var deskPort by rememberSaveable { mutableStateOf(model.settings.deskPort.toString()) }
    var code by rememberSaveable { mutableStateOf("") }
    var error by remember { mutableStateOf("") }
    var demoError by remember { mutableStateOf("") }
    // The switch shows what is so: on while the demo runs, however it was
    // started or ended (the notification can end it too).
    var demo by rememberSaveable { mutableStateOf(model.demoActive) }
    var clearTrip by remember { mutableStateOf(false) }
    LaunchedEffect(model.demoActive) { demo=model.demoActive }
    LazyColumn(Modifier.fillMaxWidth().imePadding(),contentPadding=PaddingValues(start=24.dp,end=24.dp,bottom=32.dp),verticalArrangement=Arrangement.spacedBy(10.dp)) {
        item { Text("Settings",style=MaterialTheme.typography.headlineSmall) }
        item {
            Text("Raggety ${BuildConfig.VERSION_NAME} · build ${BuildConfig.VERSION_CODE}",style=MaterialTheme.typography.bodySmall)
            TextButton(onClick=onAbout) { Text("About Raggety & release notes") }
        }
        item { Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
            FilterChip(selected=!desk,enabled=!demo,onClick={desk=false;error=""},label={Text("Data2G modem")},modifier=Modifier.testTag("seat-modem"))
            FilterChip(selected=desk,enabled=!demo,onClick={desk=true;error=""},label={Text("A Ragtime on a computer")},modifier=Modifier.testTag("seat-desk"))
        } }
        if(desk&&!demo) {
            item { DeskControls(model,deskHost,{deskHost=it},deskPort,{deskPort=it},code,{code=it}) }
            if(error.isNotEmpty())item { Text(error,color=MaterialTheme.colorScheme.error) }
            item { Row(horizontalArrangement=Arrangement.spacedBy(12.dp)) {
                Button(onClick={try {
                    model.connect(HostSettings(host,call,locator,kiss.toIntOrNull()?:0,command.toIntOrNull()?:0,false,true,deskHost,deskPort.toIntOrNull()?:0,code))
                    code="";onConnected()
                } catch(e:IllegalArgumentException){error=e.message?:"Check settings"}}) { Text("Connect") }
                OutlinedButton(onClick={model.disconnect()},enabled=state.connection!="Disconnected") { Text("Disconnect") }
            } }
        }
        if(!desk||demo)item { Row(horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            OutlinedTextField(call,{call=it},Modifier.weight(1f),label={Text("Callsign")},singleLine=true)
            OutlinedTextField(locator,{locator=it},Modifier.weight(1f),label={Text("Locator (optional)")},singleLine=true)
        } }
        // Said where the operator types them, not only in a policy.
        if(!desk||demo)item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically) {
            Text("Your callsign and locator go out with everything you send. Anyone listening can receive it.",Modifier.weight(1f),
                style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
            TextButton(onClick=onPrivacy) { Text("Privacy") }
        } }
        if(!desk||demo)item { OutlinedTextField(host,{host=it},Modifier.fillMaxWidth(),label={Text("Host name or IP address")},singleLine=true,enabled=!demo,
            // Data2G on this phone: its address and the ports it listens on unless told otherwise.
            trailingIcon={TextButton(enabled=!demo,onClick={
                host=HostSettings.LOCALHOST;kiss=HostSettings.LOCAL_KISS.toString();command=HostSettings.LOCAL_COMMAND.toString()
            }) { Text("localhost") }}) }
        if(!desk||demo)item { Row(horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            OutlinedTextField(kiss,{kiss=it},Modifier.weight(1f),label={Text("KISS port")},singleLine=true,enabled=!demo,keyboardOptions=KeyboardOptions(keyboardType=KeyboardType.Number))
            OutlinedTextField(command,{command=it},Modifier.weight(1f),label={Text("Command port")},singleLine=true,enabled=!demo,keyboardOptions=KeyboardOptions(keyboardType=KeyboardType.Number))
        } }
        if(error.isNotEmpty()&&(!desk||demo))item { Text(error,color=MaterialTheme.colorScheme.error) }
        // Connect applies the callsign, locator, host and ports above it and
        // connects to that modem, so it sits right under them.
        if(!demo&&!desk)item { Row(horizontalArrangement=Arrangement.spacedBy(12.dp)) {
            Button(onClick={try { model.connect(HostSettings(host,call,locator,kiss.toIntOrNull()?:0,command.toIntOrNull()?:0,false));onConnected() }catch(e:IllegalArgumentException){error=e.message?:"Check settings"}}) { Text("Connect") }
            OutlinedButton(onClick={model.disconnect()},enabled=state.connection!="Disconnected") { Text("Disconnect") }
        } }
        // Calls and messages while Ragtime is out of sight. Android has the last
        // word on whether any notification shows, so say when it says no.
        item {
            val context=LocalContext.current
            val allowed=remember(asked,model.alertsOn) { context.getSystemService(android.app.NotificationManager::class.java).areNotificationsEnabled() }
            Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
                Column(Modifier.weight(1f).padding(end=12.dp)) {
                    Text("Notify me of calls and messages")
                    Text(if(model.alertsOn&&!allowed)"Android is blocking Raggety's notifications." else "When a station calls you, writes to you or offers a file while Raggety is in the background.",
                        style=MaterialTheme.typography.bodySmall,color=if(model.alertsOn&&!allowed)MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                    if(model.alertsOn&&!allowed)TextButton(contentPadding=PaddingValues(0.dp),onClick={
                        context.startActivity(android.content.Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                            .putExtra(android.provider.Settings.EXTRA_APP_PACKAGE,context.packageName))
                    }) { Text("Open Android's notification settings") }
                }
                Switch(checked=model.alertsOn,modifier=Modifier.testTag("alerts-switch"),onCheckedChange={ on->
                    model.setAlerts(on)
                    if(on)onAskNotifications()
                })
            }
        }
        // The net read aloud, each station in a voice of its own.
        item {
            var actors by rememberSaveable { mutableStateOf(false) }
            Column(Modifier.fillMaxWidth(),verticalArrangement=Arrangement.spacedBy(4.dp)) {
                Text("Read aloud")
                Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    ReadMode.values().forEach { mode->
                        FilterChip(selected=model.readMode==mode,onClick={model.chooseReadMode(mode)},label={Text(mode.label)},modifier=Modifier.testTag("read-${mode.name}"))
                    }
                }
                val problem=model.speechProblem
                Text(when {
                    problem.isNotEmpty() -> problem
                    model.readMode==ReadMode.Off -> "Raggety reads nothing aloud."
                    model.readMode==ReadMode.Mine -> "Ragchews, and Broadcast lines to you, each station in a voice of its own. Hush in the top bar stops it."
                    else -> "Every line on Broadcast and in ragchews, each station in a voice of its own. Hush in the top bar stops it."
                },style=MaterialTheme.typography.bodySmall,color=if(problem.isNotEmpty())MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
                    Column(Modifier.weight(1f).padding(end=12.dp)) {
                        Text("Spell callsigns phonetically")
                        Text("Kilo Charlie Two Golf, not K C 2 G.",style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    Switch(checked=model.phonetics,onCheckedChange={model.choosePhonetics(it)})
                }
                TextButton(onClick={actors=true},enabled=model.readMode!=ReadMode.Off,contentPadding=PaddingValues(0.dp)) { Text("Voice actors…") }
            }
            if(actors)CastDialog(model,state.stations.map { it.call },onDismiss={actors=false})
        }
        item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            Text("500 Hz modes only");Switch(checked=state.narrow,onCheckedChange={model.action("narrow",it.toString())},enabled=state.ready)
        } }
        item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            Text("Pause sending");Switch(checked=state.paused,onCheckedChange={model.action("pause",it.toString())},enabled=state.ready)
        } }
        // The desktop's antenna tuner, when Raggety sits at a desktop whose rig has one:
        // the same Tune as the button by the desktop's Ear.
        state.rig?.takeIf { it.hasTuner }?.let { rig-> item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            Column(Modifier.weight(1f).padding(end=12.dp)) {
                Text("Antenna tuner")
                Text(rig.tunerRefusal.ifEmpty { "Starts the rig's tuner at the computer. Sending waits while it matches." },
                    style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Button(onClick={model.action("atu-tune")},enabled=rig.tunerRefusal.isEmpty(),modifier=Modifier.testTag("atu-tune")) { Text("Tune") }
        } } }
        // The desktop's SWR trip, while it holds sending: the same Clear as the
        // desktop's, asked first here as there.
        state.rig?.takeIf { it.swrTripped }?.let { rig-> item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            Column(Modifier.weight(1f).padding(end=12.dp)) {
                Text("SWR trip",color=MaterialTheme.colorScheme.error)
                Text(rig.swrTrip.ifEmpty { "The computer stopped sending on a high SWR." },
                    style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Button(onClick={clearTrip=true},modifier=Modifier.testTag("clear-trip")) { Text("Clear") }
        } } }
        // Last, above the note: it is for trying Ragtime out, not for every day.
        // The switch is the demo: on starts it, off ends it, and no button
        // repeats either. Not while in a ragchew on the air, which a slip of
        // the thumb would otherwise leave.
        item { Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            val onTheAir=state.active&&!model.demoActive
            Column(Modifier.weight(1f).padding(end=12.dp)) {
                Text("Demo mode")
                Text(if(onTheAir)"Leave your ragchew before trying the demo." else "Practise with simulated stations inside the app. No modem is used and nothing is transmitted.",
                    style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Switch(checked=demo,enabled=!onTheAir,modifier=Modifier.testTag("demo-switch"),onCheckedChange={ on->
                error="";demoError=""
                if(on) try {
                    model.connect(HostSettings(host,call,locator,kiss.toIntOrNull()?:0,command.toIntOrNull()?:0,true))
                    demo=true;onConnected()
                } catch(e:IllegalArgumentException) { demoError=e.message?:"Check settings" }
                else { demo=false;model.demoOff() }
            })
        } }
        // Said beside the switch: the fields it complains of are a screen away.
        if(demoError.isNotEmpty())item { Text(demoError,color=MaterialTheme.colorScheme.error) }
        item { Text(if(demo)"Demo mode keeps its own history, apart from your station's, and starts fresh each time."
            else if(desk)"The computer's Ragtime keeps data2g-host, the radio and the history; Raggety shows them and sends through it, with its callsign. Raggety keeps running when you switch to other apps."
            else "The modem runs on your separate Data2G host. Raggety keeps running when you switch to other apps. If you have notifications enabled, you can tap the notification to reopen Raggety, or tap Disconnect on the notification to end the connection.",style=MaterialTheme.typography.bodySmall) }
    }
    if(clearTrip) AlertDialog(onDismissRequest={clearTrip=false},title={Text("Clear the SWR trip?")},
        text={Text("Check the antenna, the feed line and the tuner first. Sending starts again at the computer, and a high SWR trips it again.")},
        confirmButton={TextButton(onClick={model.action("clear-trip");clearTrip=false}){Text("Clear")}},
        dismissButton={TextButton(onClick={clearTrip=false}){Text("Cancel")}})
}

/**
 * Sitting at a desktop Ragtime: the computers found on the network, or one
 * typed; its port; and the code its Phones window shows, the first time.
 */
@Composable
private fun DeskControls(model:RadioModel,host:String,onHost:(String)->Unit,port:String,onPort:(String)->Unit,code:String,onCode:(String)->Unit) {
    val context=LocalContext.current
    var found by remember { mutableStateOf<List<FoundDesk>>(emptyList()) }
    DisposableEffect(Unit) {
        val finder=DeskFinder(context) { found=it }
        finder.start()
        onDispose { finder.stop() }
    }
    var forgotten by remember { mutableStateOf(0) }
    val paired=remember(host,port,forgotten,model.snapshot.connection) { model.deskPaired(host,port.toIntOrNull() ?: 0) }
    Column(verticalArrangement=Arrangement.spacedBy(8.dp)) {
        Text("A desktop Ragtime with \"Let phones sit at this station\" ticked (Settings > Station) can be used from here, over your own network.",
            style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
        if(found.isEmpty())Text("Looking for Ragtime on this network…",style=MaterialTheme.typography.bodySmall)
        else Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
            found.take(3).forEach { d->
                FilterChip(selected=d.host==host&&d.port.toString()==port,onClick={onHost(d.host);onPort(d.port.toString())},label={Text(d.name)})
            }
        }
        Row(horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            OutlinedTextField(host,onHost,Modifier.weight(2f),label={Text("Computer's address")},singleLine=true)
            OutlinedTextField(port,onPort,Modifier.weight(1f),label={Text("Port")},singleLine=true,keyboardOptions=KeyboardOptions(keyboardType=KeyboardType.Number))
        }
        if(paired) Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.SpaceBetween) {
            Text("Paired with this computer.",Modifier.weight(1f))
            TextButton(onClick={model.forgetDesk(host,port.toIntOrNull() ?: 0);forgotten++}) { Text("Forget") }
        } else {
            OutlinedTextField(code,{ v->onCode(v.filter { it.isDigit() }.take(6)) },Modifier.fillMaxWidth().testTag("seat-code"),label={Text("Pairing code")},singleLine=true,
                keyboardOptions=KeyboardOptions(keyboardType=KeyboardType.NumberPassword))
            Text("Open View > Phones… in Ragtime on the computer and type the six digits it shows. Nothing between the phone and the computer is encrypted: pair on a network you trust.",
                style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/** Settings > Voice actors: who sounds like whom, heard and changed. */
@Composable
private fun CastDialog(model: RadioModel, heard: List<String>, onDismiss: () -> Unit) {
    // Counted, so the list is read again after each change.
    var changes by remember { mutableStateOf(0) }
    val rows=remember(changes,heard) { model.castRows(heard) }
    AlertDialog(onDismissRequest=onDismiss,title={Text("Voice actors")},
        text={ Column {
            Text("Each station is read in a voice of its own, kept from day to day. Next tries another and keeps it for that station.",
                style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
            if(rows.isEmpty())Text("Stations appear here once they are heard.",Modifier.padding(top=12.dp))
            LazyColumn(Modifier.heightIn(max=420.dp).padding(top=8.dp)) {
                items(rows,key={ it.call }) { row->
                    Row(Modifier.fillMaxWidth().padding(vertical=4.dp),verticalAlignment=Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(row.call,fontWeight=FontWeight.Bold)
                            Text(if(row.pinned)"${row.sound} (your pick)" else row.sound,style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        TextButton(onClick={model.hearActor(row.call);changes++}) { Text("Hear") }
                        TextButton(onClick={model.nextActor(row.call);changes++}) { Text("Next") }
                        if(row.pinned)TextButton(onClick={model.autoActor(row.call);changes++}) { Text("Auto") }
                    }
                }
            }
        } },
        confirmButton={TextButton(onClick=onDismiss){Text("Done")}})
}

@Composable
private fun CallDialog(onDismiss: () -> Unit, onCall: (String) -> Unit) {
    var call by rememberSaveable { mutableStateOf("") }
    AlertDialog(onDismissRequest=onDismiss,title={Text("Call station")},text={OutlinedTextField(value=call,onValueChange={call=it},singleLine=true,label={Text("Callsign")})},confirmButton={TextButton(onClick={onCall(call.trim())},enabled=call.isNotBlank()){Text("Call")}},dismissButton={TextButton(onClick=onDismiss){Text("Cancel")}})
}
