package dev.clarity.dsp.audio

/**
 * Kotlin facade over the native playback engine (libclaritydsp.so).
 *
 * All calls are thin JNI bridges. Audio samples cross the boundary in batches
 * (one call per decoded chunk); measurements come back as a single batched
 * `double[]` per poll, never per sample.
 *
 * Threading: [writePcm] is called from the decoder thread, the transport methods
 * from the UI thread, [pollMetrics] from a coroutine. The native engine
 * serialises control calls internally.
 */
class NativeAudioEngine private constructor(private val handle: Long) : AutoCloseable {

    @Volatile
    private var closed = false

    private val metricBuffer = DoubleArray(METRIC_COUNT)

    /** @return 0 on success, or an [EngineError.code]. */
    fun start(): Int = nativeStart(handle)

    fun pause(): Int = nativePause(handle)

    fun resume(): Int = nativeResume(handle)

    /** Drops queued audio. Only valid while playback is paused or stopped. */
    fun flush(): Boolean = nativeFlush(handle)

    fun setPositionFrames(frames: Long) = nativeSetPositionFrames(handle, if (frames > 0) frames else 0)

    /**
     * Pushes interleaved Float32 samples into the playback ring.
     * @return the number of frames accepted; a short count means the ring is full.
     */
    fun writePcm(samples: FloatArray, sampleOffset: Int, frames: Int): Int =
        nativeWritePcm(handle, samples, sampleOffset, frames)

    fun setGain(gain: Float) = nativeSetGain(handle, gain)

    fun signalEndOfStream() = nativeSignalEndOfStream(handle)

    fun pollMetrics(): EngineMetrics? =
        if (nativePollMetrics(handle, metricBuffer)) EngineMetrics.from(metricBuffer) else null

    override fun close() {
        if (closed) return
        closed = true
        nativeDestroy(handle)
    }

    companion object {
        const val METRIC_COUNT = 16

        init {
            System.loadLibrary("claritydsp")
        }

        /**
         * Creates and prepares an engine for a decoded source format.
         * @throws IllegalStateException when the native sink cannot be opened.
         */
        fun create(sourceSampleRate: Int, sourceChannels: Int, ringBufferSeconds: Double = 4.0): NativeAudioEngine {
            require(sourceSampleRate > 0) { "sourceSampleRate must be positive" }
            require(sourceChannels in 1..2) { "Only mono and stereo sources are supported" }
            val handle = nativeCreate(sourceSampleRate, sourceChannels, ringBufferSeconds)
            check(handle > 0) {
                if (handle < 0) {
                    "Unable to create the native audio engine: " +
                        EngineError.fromCode((-handle).toInt()).message()
                } else {
                    "Unable to create the native audio engine (out of memory)"
                }
            }
            return NativeAudioEngine(handle)
        }

        fun version(): String = nativeVersion()

        @JvmStatic
        private external fun nativeCreate(sampleRate: Int, channels: Int, ringBufferSeconds: Double): Long

        @JvmStatic
        private external fun nativeDestroy(handle: Long)

        @JvmStatic
        private external fun nativeStart(handle: Long): Int

        @JvmStatic
        private external fun nativePause(handle: Long): Int

        @JvmStatic
        private external fun nativeResume(handle: Long): Int

        @JvmStatic
        private external fun nativeFlush(handle: Long): Boolean

        @JvmStatic
        private external fun nativeSetPositionFrames(handle: Long, frames: Long)

        @JvmStatic
        private external fun nativeWritePcm(
            handle: Long,
            samples: FloatArray,
            sampleOffset: Int,
            frames: Int,
        ): Int

        @JvmStatic
        private external fun nativeSetGain(handle: Long, gain: Float)

        @JvmStatic
        private external fun nativeSignalEndOfStream(handle: Long)

        @JvmStatic
        private external fun nativePollMetrics(handle: Long, out: DoubleArray): Boolean

        @JvmStatic
        private external fun nativeVersion(): String
    }
}

/** Mirrors clarity::EngineState. */
enum class EngineState(val code: Int) {
    Idle(0),
    Starting(1),
    Playing(2),
    Paused(3),
    Completed(4),
    Stopped(5),
    Error(6);

    companion object {
        fun fromCode(code: Int): EngineState = entries.firstOrNull { it.code == code } ?: Idle
    }
}

/** Mirrors clarity::EngineError. */
enum class EngineError(val code: Int) {
    None(0),
    InvalidConfig(1),
    SinkOpenFailed(2),
    SinkStartFailed(3),
    StreamDisconnected(4),
    NotPrepared(5),
    SinkPauseFailed(6);

    fun message(): String = when (this) {
        None -> "No error"
        InvalidConfig -> "Unsupported sample rate or channel count"
        SinkOpenFailed -> "Could not open an audio output stream"
        SinkStartFailed -> "Could not start the audio output stream"
        StreamDisconnected -> "Audio output was disconnected (device or route change)"
        NotPrepared -> "Audio engine is not prepared"
        SinkPauseFailed -> "Could not pause the audio output stream"
    }

    companion object {
        fun fromCode(code: Int): EngineError = entries.firstOrNull { it.code == code } ?: None
    }
}

/** Mirrors clarity::MetricIndex / clarity::EngineMetrics. */
data class EngineMetrics(
    val positionFrames: Long,
    val renderedFrames: Long,
    val underrunEvents: Long,
    val underrunFrames: Long,
    val clippedSamples: Long,
    val queueFullEvents: Long,
    val queuedFrames: Int,
    val state: EngineState,
    val outputSampleRate: Int,
    val resampling: Boolean,
    val outputChannels: Int,
    val error: EngineError,
    val blockPeak: Double,
    val sessionPeak: Double,
    val gain: Double,
    val endOfStream: Boolean,
) {
    companion object {
        fun from(values: DoubleArray): EngineMetrics {
            require(values.size >= NativeAudioEngine.METRIC_COUNT) { "Metric buffer too small" }
            return EngineMetrics(
                positionFrames = values[0].toLong(),
                renderedFrames = values[1].toLong(),
                underrunEvents = values[2].toLong(),
                underrunFrames = values[3].toLong(),
                clippedSamples = values[4].toLong(),
                queueFullEvents = values[5].toLong(),
                queuedFrames = values[6].toInt(),
                state = EngineState.fromCode(values[7].toInt()),
                outputSampleRate = values[8].toInt(),
                resampling = values[9] != 0.0,
                outputChannels = values[10].toInt(),
                error = EngineError.fromCode(values[11].toInt()),
                blockPeak = values[12],
                sessionPeak = values[13],
                gain = values[14],
                endOfStream = values[15] != 0.0,
            )
        }
    }
}
