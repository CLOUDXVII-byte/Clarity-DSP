package dev.clarity.dsp.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.Button
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.clarity.dsp.AudioController
import dev.clarity.dsp.AudioController.PlaybackState

@Composable
fun PlayerScreen(
    state: AudioController.PlayerState,
    onOpenFile: (android.net.Uri) -> Unit,
    onTogglePlay: () -> Unit,
    onSeek: (Long) -> Unit,
    onGainChange: (Float) -> Unit,
) {
    val openDocument = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            onOpenFile(uri)
        }
    }

    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item {
            SectionCard(
                title = "Source",
                subtitle = "Opened through the Storage Access Framework. No storage permission is requested.",
            ) {
                val file = state.file
                if (file == null) {
                    Text(
                        text = "No audio file loaded.",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    Text(file.displayName, style = MaterialTheme.typography.titleMedium)
                    MetricRow("Container codec", file.codecMime)
                    MetricRow("Source rate", formatSampleRate(file.sampleRate))
                    MetricRow("Source channels", formatChannels(file.channelCount))
                    MetricRow("Duration", formatDurationUs(file.durationUs))
                }
                Button(
                    onClick = { openDocument.launch(arrayOf("audio/*")) },
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(if (state.file == null) "Open audio file" else "Open another file")
                }
            }
        }

        if (state.file != null) {
            item {
                SectionCard(title = "Transport", subtitle = "Playback is bit-transparent: samples reach Oboe unmodified.") {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(12.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        FilledTonalButton(onClick = onTogglePlay) {
                            Text(if (state.playback == PlaybackState.Playing) "Pause" else "Play")
                        }
                        StateChip(
                            text = state.playback.name,
                            container = MaterialTheme.colorScheme.surfaceVariant,
                            content = MaterialTheme.colorScheme.onSurface,
                        )
                    }

                    SeekBar(state = state, onSeek = onSeek)

                    Text(
                        text = "Output level",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Slider(
                        value = state.gain,
                        onValueChange = onGainChange,
                        valueRange = 0.0f..1.0f,
                    )

                    if (state.message != null) {
                        Text(
                            text = state.message,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error,
                        )
                    }
                }
            }

            item {
                SectionCard(
                    title = "Output integrity",
                    subtitle = "Measured in the playback path. Unity gain leaves samples untouched.",
                ) {
                    val metrics = state.metrics
                    MetricRow("Session peak", formatDecibels(metrics?.sessionPeak ?: 0.0), accent = true)
                    MetricRow("Last block peak", formatDecibels(metrics?.blockPeak ?: 0.0))
                    MetricRow("Clipped samples", (metrics?.clippedSamples ?: 0L).toString())
                    MetricRow("Underrun events", (metrics?.underrunEvents ?: 0L).toString())
                    MetricRow("Underrun frames", (metrics?.underrunFrames ?: 0L).toString())
                    MetricRow("Queue-full events", (metrics?.queueFullEvents ?: 0L).toString())
                    MetricRow("Queued frames", (metrics?.queuedFrames ?: 0).toString())
                }
            }

            item {
                SectionCard(title = "Output stream") {
                    MetricRow("Source rate", formatSampleRate(state.sampleRate))
                    MetricRow("Output rate", formatSampleRate(state.outputSampleRate))
                    MetricRow("Output channels", formatChannels(state.metrics?.outputChannels ?: 0))
                    MetricRow(
                        "Resampling",
                        if (state.resampling) "active (linear interpolation)" else "not required",
                        accent = state.resampling,
                    )
                    MetricRow("Engine state", state.metrics?.state?.name ?: "-")
                    MetricRow("Gain", String.format(java.util.Locale.US, "%.2f", state.gain))
                }
            }
        }

        item {
            Text(
                text = "Analysis modules (RMS, spectral flux, envelope, transient " +
                    "detection) arrive in Phase 3-4. This build plays audio and reports " +
                    "output integrity only.",
                modifier = Modifier.padding(horizontal = 4.dp, vertical = 8.dp),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun SeekBar(state: AudioController.PlayerState, onSeek: (Long) -> Unit) {
    var dragging by remember { mutableStateOf(false) }
    var dragFraction by remember { mutableFloatStateOf(0f) }

    val durationUs = state.durationUs
    val positionFraction = if (durationUs > 0) {
        (state.positionUs.toDouble() / durationUs.toDouble()).coerceIn(0.0, 1.0).toFloat()
    } else {
        0f
    }

    Column(modifier = Modifier.fillMaxWidth()) {
        Slider(
            value = if (dragging) dragFraction else positionFraction,
            onValueChange = { value ->
                dragging = true
                dragFraction = value
            },
            onValueChangeFinished = {
                dragging = false
                if (durationUs > 0) {
                    onSeek((dragFraction.toDouble() * durationUs).toLong())
                }
            },
            enabled = durationUs > 0,
        )
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(top = 2.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text(
                text = formatDurationUs(state.positionUs),
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Text(
                text = formatDurationUs(durationUs),
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}
