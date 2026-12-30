package dev.clarity.dsp

import dev.clarity.dsp.audio.EngineMetrics
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Holds the measurement data that the native engine publishes in batches.
 *
 * v0.1 (Phase 1-2) carries output-integrity measurements only: peak levels,
 * clipping counts, underruns and queue state. RMS, spectral flux, envelope and
 * transient measurements arrive with the Phase 4 analysis pipeline and will be
 * appended here; nothing in this class fabricates values.
 */
class AnalysisRepository {

    data class Snapshot(
        val metrics: EngineMetrics? = null,
        val peakHistory: List<Float> = emptyList(),
    )

    private val peaks = ArrayDeque<Float>()
    private val _snapshot = MutableStateFlow(Snapshot())
    val snapshot: StateFlow<Snapshot> = _snapshot.asStateFlow()

    fun record(metrics: EngineMetrics) {
        peaks.addLast(metrics.blockPeak.toFloat())
        while (peaks.size > MAX_PEAK_SAMPLES) {
            peaks.removeFirst()
        }
        _snapshot.value = Snapshot(metrics = metrics, peakHistory = peaks.toList())
    }

    fun clear() {
        peaks.clear()
        _snapshot.value = Snapshot()
    }

    companion object {
        const val MAX_PEAK_SAMPLES = 120
    }
}
