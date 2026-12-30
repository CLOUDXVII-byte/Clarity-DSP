package dev.clarity.dsp.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.unit.dp
import dev.clarity.dsp.AnalysisRepository
import dev.clarity.dsp.AudioController

@Composable
fun AnalyzerScreen(state: AudioController.PlayerState, snapshot: AnalysisRepository.Snapshot) {
    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item {
            SectionCard(
                title = "Analysis pipeline",
                subtitle = "Status: not implemented in v0.1 Phase 1-2.",
            ) {
                Text(
                    text = "The measurement pipeline (RMS, spectral flux, envelope tracking, " +
                        "transient detection) is Phase 3-4 work. No placeholder values are shown " +
                        "here: everything on this screen comes from the native engine's " +
                        "output-integrity counters.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }

        item {
            SectionCard(
                title = "Output block peak",
                subtitle = "Most recent audio-callback block peak, polled at 10 Hz. Not a waveform.",
            ) {
                PeakStrip(snapshot.peakHistory)
                MetricRow("Last block", formatDecibels(snapshot.metrics?.blockPeak ?: 0.0), accent = true)
                MetricRow("Session peak", formatDecibels(snapshot.metrics?.sessionPeak ?: 0.0))
                MetricRow("Clipped samples", (snapshot.metrics?.clippedSamples ?: 0L).toString())
            }
        }

        item {
            SectionCard(
                title = "Pending measurements",
                subtitle = "Listed for transparency; none of these are computed yet.",
            ) {
                MetricRow("Short-time RMS (frame/hop)", "Phase 4")
                MetricRow("Spectral flux (FFT 1024, hop 256)", "Phase 4")
                MetricRow("Attack / decay envelope", "Phase 4")
                MetricRow("Transient events with timestamps", "Phase 5")
                MetricRow("Waveform + event markers", "Phase 6")
            }
        }

        item {
            SectionCard(title = "Engine counters") {
                MetricRow("Playback state", state.playback.name)
                MetricRow("Position", formatDurationUs(state.positionUs))
                MetricRow("Queued frames", (snapshot.metrics?.queuedFrames ?: 0).toString())
                MetricRow("Underrun events", (snapshot.metrics?.underrunEvents ?: 0L).toString())
                MetricRow("Underrun frames", (snapshot.metrics?.underrunFrames ?: 0L).toString())
                MetricRow("Queue-full events", (snapshot.metrics?.queueFullEvents ?: 0L).toString())
                MetricRow("Rendered frames", (snapshot.metrics?.renderedFrames ?: 0L).toString())
            }
        }
    }
}

@Composable
private fun PeakStrip(history: List<Float>) {
    val barColor = MaterialTheme.colorScheme.primary
    val idleColor = MaterialTheme.colorScheme.surfaceVariant
    val background = MaterialTheme.colorScheme.surfaceVariant

    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Canvas(
            modifier = Modifier
                .fillMaxWidth()
                .height(96.dp),
        ) {
            drawRect(color = background, size = size)
            val slots = AnalysisRepository.MAX_PEAK_SAMPLES
            val slotWidth = size.width / slots
            val barWidth = slotWidth * 0.7f
            history.forEachIndexed { index, peak ->
                val amplitude = peak.coerceIn(0.0f, 1.0f)
                val barHeight = size.height * amplitude
                drawRect(
                    color = if (amplitude > 0f) barColor else idleColor,
                    topLeft = Offset(index * slotWidth, size.height - barHeight),
                    size = Size(barWidth, barHeight.coerceAtLeast(1f)),
                )
            }
        }
        Text(
            text = if (history.isEmpty()) {
                "No samples captured yet."
            } else {
                "${history.size} of ${AnalysisRepository.MAX_PEAK_SAMPLES} poll slots · linear amplitude 0-1"
            },
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
