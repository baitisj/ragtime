package org.ragtime.radio

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp

/** The sheet for a voice clip: pick the rate, record, hear it as it will arrive, send. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun VoiceSheet(model: RadioModel, draft: VoiceDraft) {
    ModalBottomSheet(onDismissRequest = { model.cancelVoice() }, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().padding(start = 24.dp, end = 24.dp, bottom = 32.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text(if (draft.target.isEmpty()) "Broadcast a voice clip" else "Send a voice clip to ${draft.target}", style = MaterialTheme.typography.headlineSmall)
            val rates = model.voiceRates
            if (rates.isEmpty()) {
                Text(model.voiceProblem.ifEmpty { "Voice is not available on this phone" }, color = MaterialTheme.colorScheme.error)
                return@Column
            }
            Text("Rate, in bits a second: slower takes less airtime and sounds rougher.", style = MaterialTheme.typography.bodySmall)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for (codec in rates) FilterChip(selected = draft.codec == codec, enabled = !draft.recording,
                    onClick = { model.chooseVoiceRate(codec) }, label = { Text(VoiceRates.label(codec)) })
            }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                if (draft.recording) Button(onClick = { model.stopRecording() }, modifier = Modifier.testTag("voice-stop")) { Text("Stop") }
                else FilledTonalButton(onClick = { model.recordVoice() }, enabled = !draft.busy, modifier = Modifier.testTag("voice-record")) {
                    Text(if (draft.seconds > 0) "Record again" else "Record")
                }
                Text(VoiceRates.clock(draft.seconds) + if (draft.recording) "  recording…" else "", style = MaterialTheme.typography.titleMedium)
            }
            when {
                draft.error.isNotEmpty() -> Text(draft.error, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                draft.busy -> Text("Coding the clip…", style = MaterialTheme.typography.bodySmall)
                draft.ready -> Text("${draft.bytes} bytes at ${VoiceRates.label(draft.codec)} bit/s; quiet pauses cost almost nothing.",
                    style = MaterialTheme.typography.bodySmall, modifier = Modifier.testTag("voice-bytes"))
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = { if (model.playingVoice == RadioModel.DRAFT_VOICE) model.stopVoice() else model.hearDraftVoice() },
                    enabled = draft.ready && !draft.recording) {
                    Text(if (model.playingVoice == RadioModel.DRAFT_VOICE) "Stop" else "Hear it")
                }
                Spacer(Modifier.weight(1f))
                TextButton(onClick = { model.cancelVoice() }) { Text("Throw away") }
                Button(onClick = { model.sendVoice() }, enabled = draft.ready && !draft.recording && !draft.busy, modifier = Modifier.testTag("voice-send")) { Text("Send") }
            }
        }
    }
}

/** Play or Stop for a voice clip on a card, once its file is whole. */
@Composable
internal fun VoiceButton(model: RadioModel, path: String) {
    val playing = model.playingVoice == path
    TextButton(onClick = { if (playing) model.stopVoice() else model.playVoice(path) }, modifier = Modifier.testTag("voice-play")) {
        Text(if (playing) "Stop" else "▶ Play voice clip")
    }
}
