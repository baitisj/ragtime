package org.ragtime.radio

import android.graphics.Bitmap
import android.graphics.Matrix
import android.os.Handler
import android.os.Looper
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageCapture
import androidx.camera.core.ImageCaptureException
import androidx.camera.core.ImageProxy
import androidx.camera.view.CameraController
import androidx.camera.view.LifecycleCameraController
import androidx.camera.view.PreviewView
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.Executors

/**
 * The camera, from the + beside the entry line (docs/ANDROID.md, "Pictures"):
 * CameraX takes one still, the right way up, and it goes straight into the
 * picture sheet. Nothing is saved to the phone's gallery; the still is
 * kept in memory only, until it is sent or the sheet is cancelled.
 */
internal object Camera {
    /** "camera-20261201-1412": the still's name, by the UTC time it was taken. */
    fun stillName(now: Long = System.currentTimeMillis()): String =
        "camera-" + SimpleDateFormat("yyyyMMdd-HHmm", Locale.ROOT).apply { timeZone = TimeZone.getTimeZone("UTC") }.format(Date(now))

    /** The still as the camera gave it, turned the way up it says and no bigger than the sheet shrinks from. */
    fun upright(image: ImageProxy): Bitmap {
        val raw = image.toBitmap()
        val longest = maxOf(raw.width, raw.height)
        val scale = if (longest > Pictures.MAX_PICKED) Pictures.MAX_PICKED.toFloat() / longest else 1f
        val turn = image.imageInfo.rotationDegrees
        if (turn == 0 && scale == 1f) return raw
        val matrix = Matrix().apply { postScale(scale, scale); postRotate(turn.toFloat()) }
        return Bitmap.createBitmap(raw, 0, 0, raw.width, raw.height, matrix, true).also { if (it !== raw) raw.recycle() }
    }
}

/** Full screen: the viewfinder, a shutter, the other camera, and Close. One still, then it closes. */
@Composable
internal fun CameraCapture(onTaken: (Bitmap) -> Unit, onClose: () -> Unit) {
    val context = LocalContext.current
    val owner = LocalLifecycleOwner.current
    val controller = remember {
        LifecycleCameraController(context).apply {
            setEnabledUseCases(CameraController.IMAGE_CAPTURE)
            imageCaptureMode = ImageCapture.CAPTURE_MODE_MINIMIZE_LATENCY
        }
    }
    // The still is turned and shrunk off the main thread.
    val work = remember { Executors.newSingleThreadExecutor { r -> Thread(r, "ragtime-camera") } }
    val main = remember { Handler(Looper.getMainLooper()) }
    var front by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf("") }
    DisposableEffect(owner) {
        controller.bindToLifecycle(owner)
        onDispose { controller.unbind(); work.shutdown() }
    }
    LaunchedEffect(front) {
        val wanted = if (front) CameraSelector.DEFAULT_FRONT_CAMERA else CameraSelector.DEFAULT_BACK_CAMERA
        // A phone with one camera keeps the one it has.
        if (runCatching { controller.hasCamera(wanted) }.getOrDefault(true)) controller.cameraSelector = wanted
    }
    fun shoot() {
        if (busy) return
        busy = true; problem = ""
        controller.takePicture(work, object : ImageCapture.OnImageCapturedCallback() {
            override fun onCaptureSuccess(image: ImageProxy) {
                val still = runCatching { Camera.upright(image) }
                image.close()
                main.post {
                    busy = false
                    still.onSuccess { onTaken(it) }.onFailure { problem = it.message ?: "The picture could not be read" }
                }
            }
            override fun onError(exception: ImageCaptureException) {
                main.post { busy = false; problem = exception.message ?: "The camera could not take the picture" }
            }
        })
    }
    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Box(Modifier.fillMaxSize().background(Color.Black).testTag("camera")) {
            AndroidView(factory = { PreviewView(it).apply { this.controller = controller; scaleType = PreviewView.ScaleType.FIT_CENTER } },
                modifier = Modifier.fillMaxSize())
            Column(Modifier.align(Alignment.BottomCenter).fillMaxWidth().padding(bottom = 32.dp),
                horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(16.dp)) {
                if (problem.isNotEmpty()) Text(problem, color = Color.White, style = MaterialTheme.typography.bodySmall)
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
                    TextButton(onClick = onClose) { Text("Close", color = Color.White) }
                    Box(Modifier.size(72.dp).clip(CircleShape).border(4.dp, Color.White, CircleShape).padding(8.dp).clip(CircleShape)
                        .background(if (busy) Color.Gray else Color.White).clickable(enabled = !busy) { shoot() }
                        .semantics { contentDescription = "Take the picture" }.testTag("camera-shutter"))
                    TextButton(onClick = { front = !front }) { Text(if (front) "Back camera" else "Front camera", color = Color.White) }
                }
            }
        }
    }
}
