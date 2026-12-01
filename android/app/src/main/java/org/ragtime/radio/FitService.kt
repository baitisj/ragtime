package org.ragtime.radio

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import androidx.core.content.ContextCompat

/**
 * Keeps a Cool-chic fit going (docs/ANDROID.md, "Pictures"): minutes of
 * CPU, so a foreground service of its own holds the phone awake and shows
 * how far it has got, with Stop, while the operator does something else
 * or puts the phone away. The fit itself is the model's (RadioModel's
 * startFit, on a native thread); this service only watches it and stops
 * when it ends. It runs whether or not Raggety is connected.
 */
class FitService : Service() {
    private val handler = Handler(Looper.getMainLooper())
    private val model get() = RadioRuntime.model(this)
    private var wakeLock: PowerManager.WakeLock? = null
    private var shown = -1
    private val update = object : Runnable {
        override fun run() {
            val draft = model.pictureDraft
            if (draft == null || !draft.fitting) { stopSelf(); return }
            val percent = (draft.fit * 100).toInt()
            if (percent != shown) { shown = percent; getSystemService(NotificationManager::class.java).notify(ID, progress(draft)) }
            handler.postDelayed(this, 1000)
        }
    }
    override fun onBind(intent: Intent?): IBinder? = null
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == STOP) { model.stopFit(); stopSelf(); return START_NOT_STICKY }
        channel(this)
        try {
            val notice = progress(model.pictureDraft)
            if (Build.VERSION.SDK_INT >= 34) startForeground(ID, notice, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
            else startForeground(ID, notice)
            if (wakeLock == null) wakeLock = (getSystemService(POWER_SERVICE) as PowerManager)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Ragtime:fit").apply { setReferenceCounted(false) }
            // Ten minutes at most at a time, renewed while the fit runs.
            wakeLock?.acquire(10 * 60 * 1000L)
            handler.removeCallbacks(update); handler.post(update)
        } catch (e: Exception) {
            // Android said no (from the background, say): the fit goes on while Raggety is in sight.
            stopSelf()
        }
        return START_NOT_STICKY
    }
    override fun onDestroy() {
        handler.removeCallbacks(update)
        if (wakeLock?.isHeld == true) wakeLock?.release()
        super.onDestroy()
    }
    private fun progress(draft: PictureDraft?): Notification {
        val percent = ((draft?.fit ?: 0.0) * 100).toInt().coerceIn(0, 100)
        val stop = PendingIntent.getService(this, 2, Intent(this, FitService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
        val left = draft?.fitLeft.orEmpty()
        return Notification.Builder(this, CHANNEL).setContentTitle("Fitting a Cool-chic picture")
            .setContentText("$percent%" + (if (left.isNotEmpty()) ", $left left" else ""))
            .setSmallIcon(R.drawable.ic_stat_ragtime).setContentIntent(open(this))
            .setProgress(100, percent, false).setOngoing(true).setOnlyAlertOnce(true)
            .addAction(Notification.Action.Builder(null, "Stop", stop).build()).build()
    }
    companion object {
        const val CHANNEL = "ragtime.fitting"
        const val STOP = "org.ragtime.radio.STOP_FIT"
        private const val ID = 2
        private const val READY = 3
        private fun channel(context: Context) {
            context.getSystemService(NotificationManager::class.java)
                .createNotificationChannel(NotificationChannel(CHANNEL, "Picture fitting", NotificationManager.IMPORTANCE_LOW))
        }
        private fun open(context: Context) = PendingIntent.getActivity(context, 0, Intent(context, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        /** A fit has started: the service watches it. */
        internal fun start(context: Context) {
            runCatching { ContextCompat.startForegroundService(context, Intent(context, FitService::class.java)) }
        }
        /** Raggety is in sight: the ready notice has done its job. */
        internal fun seen(context: Context) {
            runCatching { context.getSystemService(NotificationManager::class.java).cancel(READY) }
        }
        /** A fit has ended with a picture while Raggety was out of sight: said quietly, for a phone that was put away. */
        internal fun finished(context: Context) {
            runCatching {
                channel(context)
                context.getSystemService(NotificationManager::class.java).notify(READY,
                    Notification.Builder(context, CHANNEL).setContentTitle("The Cool-chic picture is ready")
                        .setContentText("Open Raggety to send it.").setSmallIcon(R.drawable.ic_stat_ragtime)
                        .setContentIntent(open(context)).setAutoCancel(true).setTimeoutAfter(10 * 60 * 1000L).build())
            }
        }
    }
}
