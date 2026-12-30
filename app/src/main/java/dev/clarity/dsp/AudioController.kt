package dev.clarity.dsp

import android.content.Context
import android.net.Uri
import dev.clarity.dsp.audio.EngineError
import dev.clarity.dsp.audio.EngineMetrics
import dev.clarity.dsp.audio.EngineState
import dev.clarity.dsp.audio.NativeAudioEngine
import dev.clarity.dsp.audio.PcmDecoder
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

/**
 * Orchestrates the decode thread, the native playback engine and the UI state.
 *
 * Playback chain: MediaExtractor -> MediaCodec -> Float32 -> native ring (SPSC)
 * -> Oboe. The analysis path is intentionally absent in Phase 2; it will tap the
 * same ring buffer without touching the samples handed to Oboe.
 *
 * Control operations (open, play, pause, seek, reconnect) are serialised through
 * [controlMutex] so a fast play/pause tap cannot interleave with a rebuild.
 */
class AudioController(context: Context) {

    enum class PlaybackState { Idle, Preparing, Ready, Playing, Paused, Completed, Error }

    data class PlayerState(
        val file: AudioFileManager.AudioFileInfo? = null,
        val playback: PlaybackState = PlaybackState.Idle,
        val positionFrames: Long = 0L,
        val durationFrames: Long = 0L,
        val sampleRate: Int = 0,
        val channelCount: Int = 0,
        val outputSampleRate: Int = 0,
        val resampling: Boolean = false,
        val metrics: EngineMetrics? = null,
        val gain: Float = 1.0f,
        val message: String? = null,
    ) {
        val durationUs: Long
            get() = if (sampleRate > 0) durationFrames * 1_000_000L / sampleRate else 0L

        val positionUs: Long
            get() = if (sampleRate > 0) positionFrames * 1_000_000L / sampleRate else 0L
    }

    private val appContext = context.applicationContext
    private val fileManager = AudioFileManager(appContext)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val controlMutex = Mutex()

    private val _state = MutableStateFlow(PlayerState())
    val state: StateFlow<PlayerState> = _state.asStateFlow()

    val analysis = AnalysisRepository()

    private var engine: NativeAudioEngine? = null
    private var decoder: PcmDecoder? = null
    private var metricsJob: Job? = null
    private var playRequested = false
    private var reconnecting = false
    private var reconnectAttempts = 0
    private var decoderError: String? = null

    private val sink = object : PcmDecoder.Sink {
        override fun onPcm(samples: FloatArray, sampleOffset: Int, frames: Int): Int =
            engine?.writePcm(samples, sampleOffset, frames) ?: 0

        override fun onSeekApplied(targetUs: Long, sampleRate: Int) {
            val current = engine ?: return
            current.pause()
            current.flush()
            val frames = targetUs * sampleRate / 1_000_000L
            current.setPositionFrames(frames)
            if (playRequested) {
                current.resume()
            }
            _state.update { it.copy(positionFrames = frames) }
        }

        override fun onCompleted() {
            engine?.signalEndOfStream()
        }

        override fun onError(message: String) {
            decoderError = message
            _state.update { it.copy(playback = PlaybackState.Error, message = message) }
        }
    }

    fun openFile(uri: Uri) = launchControl { openFileLocked(uri) }

    fun play() {
        playRequested = true
        decoderError = null
        launchControl { playLocked() }
    }

    fun pause() {
        playRequested = false
        launchControl { pauseLocked() }
    }

    fun togglePlayPause() {
        if (_state.value.playback == PlaybackState.Playing) pause() else play()
    }

    fun seekTo(positionUs: Long) {
        val sampleRate = _state.value.sampleRate
        if (sampleRate <= 0 || decoder == null) return

        val durationUs = _state.value.durationUs
        val clampedUs = if (durationUs > 0) {
            positionUs.coerceIn(0L, durationUs)
        } else {
            positionUs.coerceAtLeast(0L)
        }
        _state.update { it.copy(positionFrames = clampedUs * sampleRate / 1_000_000L) }
        launchControl { decoder?.requestSeek(clampedUs, waitForApply = false) }
    }

    fun setGain(gain: Float) {
        val clamped = gain.coerceIn(0.0f, 1.0f)
        engine?.setGain(clamped)
        _state.update { it.copy(gain = clamped) }
    }

    fun close() {
        releasePlayback()
        scope.cancel()
    }

    private fun launchControl(block: suspend () -> Unit) {
        scope.launch { controlMutex.withLock { block() } }
    }

    private suspend fun openFileLocked(uri: Uri) {
        releasePlayback()
        decoderError = null
        _state.update { it.copy(playback = PlaybackState.Preparing, message = null) }
        try {
            fileManager.takePersistableReadPermission(uri)
            val info = fileManager.describe(uri)

            val newDecoder = PcmDecoder(appContext, uri)
            decoder = newDecoder
            val format = newDecoder.open()

            val newEngine = NativeAudioEngine.create(format.sampleRate, format.channelCount)
            newEngine.setGain(_state.value.gain)
            engine = newEngine

            playRequested = false
            reconnectAttempts = 0
            analysis.clear()
            newDecoder.start(sink)

            _state.update {
                it.copy(
                    file = info,
                    playback = PlaybackState.Ready,
                    positionFrames = 0L,
                    durationFrames = if (format.durationUs > 0) {
                        format.durationUs * format.sampleRate / 1_000_000L
                    } else {
                        0L
                    },
                    sampleRate = format.sampleRate,
                    channelCount = format.channelCount,
                    outputSampleRate = format.sampleRate,
                    resampling = false,
                    message = null,
                )
            }
            startMetricsPolling()
        } catch (throwable: Throwable) {
            releasePlayback()
            _state.update {
                it.copy(
                    playback = PlaybackState.Error,
                    message = throwable.message ?: "Could not open the selected file.",
                )
            }
        }
    }

    private suspend fun playLocked() {
        val current = engine ?: return
        if (_state.value.playback == PlaybackState.Completed) {
            decoder?.requestSeek(0L, waitForApply = true)
        }
        if (!playRequested) return

        when (val result = current.start()) {
            0 -> _state.update { it.copy(playback = PlaybackState.Playing, message = null) }
            EngineError.StreamDisconnected.code -> rebuildAfterDisconnect()
            else -> _state.update {
                it.copy(playback = PlaybackState.Error, message = EngineError.fromCode(result).message())
            }
        }
    }

    private suspend fun pauseLocked() {
        val current = engine ?: return
        val result = current.pause()
        if (result == 0) {
            _state.update { it.copy(playback = PlaybackState.Paused) }
        } else {
            _state.update {
                it.copy(playback = PlaybackState.Error, message = EngineError.fromCode(result).message())
            }
        }
    }

    private fun startMetricsPolling() {
        metricsJob?.cancel()
        metricsJob = scope.launch {
            while (isActive) {
                val current = engine ?: break
                val metrics = current.pollMetrics()
                if (metrics != null) {
                    applyMetrics(metrics)
                }
                delay(POLL_INTERVAL_MS)
            }
        }
    }

    private fun applyMetrics(metrics: EngineMetrics) {
        analysis.record(metrics)
        val decodeFailure = decoderError
        _state.update { state ->
            // A decoder failure stays visible until the user retries; engine
            // counters must not mask it by reporting a healthy stream state.
            val playback = when {
                decodeFailure != null -> PlaybackState.Error
                metrics.state == EngineState.Error -> PlaybackState.Error
                metrics.state == EngineState.Playing -> PlaybackState.Playing
                metrics.state == EngineState.Paused -> PlaybackState.Paused
                metrics.state == EngineState.Completed -> PlaybackState.Completed
                else -> state.playback
            }
            state.copy(
                playback = playback,
                positionFrames = metrics.positionFrames,
                outputSampleRate = metrics.outputSampleRate,
                resampling = metrics.resampling,
                metrics = metrics,
                message = when {
                    decodeFailure != null -> decodeFailure
                    metrics.state == EngineState.Error -> metrics.error.message()
                    else -> null
                },
            )
        }

        if (metrics.state == EngineState.Error &&
            metrics.error == EngineError.StreamDisconnected &&
            !reconnecting
        ) {
            reconnecting = true
            launchControl {
                rebuildAfterDisconnect()
                reconnecting = false
            }
        }
    }

    /**
     * The Oboe stream is closed by the platform on device or route changes and
     * cannot be reused, so the native engine is rebuilt at the current position.
     * One attempt per disconnect is made; a second failure is reported to the UI.
     */
    private suspend fun rebuildAfterDisconnect() {
        val format = decoder?.outputFormat ?: return
        if (reconnectAttempts >= 1) {
            _state.update {
                it.copy(playback = PlaybackState.Error, message = EngineError.StreamDisconnected.message())
            }
            return
        }
        reconnectAttempts += 1
        decoderError = null

        val positionUs = _state.value.positionUs
        val gain = _state.value.gain
        engine?.close()
        engine = null

        try {
            val rebuilt = NativeAudioEngine.create(format.sampleRate, format.channelCount)
            rebuilt.setGain(gain)
            engine = rebuilt
            decoder?.requestSeek(positionUs, waitForApply = true)
            val result = rebuilt.start()
            if (result == 0) {
                _state.update {
                    it.copy(
                        playback = PlaybackState.Playing,
                        outputSampleRate = format.sampleRate,
                        resampling = false,
                        message = null,
                    )
                }
            } else {
                _state.update {
                    it.copy(playback = PlaybackState.Error, message = EngineError.fromCode(result).message())
                }
            }
        } catch (throwable: Throwable) {
            _state.update {
                it.copy(
                    playback = PlaybackState.Error,
                    message = throwable.message ?: "Audio output could not be restored.",
                )
            }
        }
    }

    private fun releasePlayback() {
        metricsJob?.cancel()
        metricsJob = null
        decoder?.close()
        decoder = null
        engine?.close()
        engine = null
        playRequested = false
        reconnecting = false
    }

    companion object {
        private const val POLL_INTERVAL_MS = 100L
    }
}
