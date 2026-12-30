package dev.clarity.dsp.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.clarity.dsp.AudioController
import dev.clarity.dsp.audio.NativeAudioEngine

@Composable
fun SettingsScreen(state: AudioController.PlayerState) {
    val nativeVersion = remember { runCatching { NativeAudioEngine.version() }.getOrDefault("unavailable") }

    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item {
            SectionCard(title = "Engine", subtitle = "Fixed for v0.1; configurable in a later phase.") {
                MetricRow("Ring buffer", "4.0 s of source audio")
                MetricRow("Prefill before playback", "150 ms")
                MetricRow("Internal format", "Float32 interleaved")
                MetricRow("Min / target SDK", "26 / 35")
                MetricRow("Native build", nativeVersion)
            }
        }

        item {
            SectionCard(title = "Current stream") {
                MetricRow("Source rate", formatSampleRate(state.sampleRate))
                MetricRow("Source channels", formatChannels(state.channelCount))
                MetricRow("Output rate", formatSampleRate(state.outputSampleRate))
                MetricRow(
                    "Resampling",
                    if (state.resampling) "active (linear)" else "not required",
                    accent = state.resampling,
                )
            }
        }

        item {
            SectionCard(
                title = "Analysis parameters",
                subtitle = "Planned values. The analyzers that consume them are not implemented yet.",
            ) {
                MetricRow("FFT window", "1024 samples (Hann)")
                MetricRow("Hop size", "256 samples")
                MetricRow("Initial analysis rate", "48.0 kHz")
                MetricRow("Detection sensitivity", "0.50 (normalised)")
                MetricRow("Channel mode", "independent L/R")
                Text(
                    text = "These controls stay read-only until the Phase 4 analyzers exist, " +
                        "so the UI never implies that a setting is in effect when it is not.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }

        item {
            SectionCard(title = "About") {
                Text(
                    text = "Clarity DSP 0.1.0 - analysis-only laboratory. Playback is bit-transparent " +
                        "at unity gain. No enhancement, loudness normalisation or stereo processing " +
                        "is applied.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}
