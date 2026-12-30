package dev.clarity.dsp.audio

import android.content.Context
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.net.Uri
import android.os.Process
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference

/**
 * Streaming decoder: MediaExtractor -> MediaCodec -> Float32 -> [Sink].
 *
 * The decoder owns its own thread. It never blocks the audio callback; when the
 * native ring is full it backs off (2 ms sleeps) until the engine has drained
 * some audio. Seeking is performed on this thread so the codec, the extractor
 * and the native ring are always flushed in one order.
 */
class PcmDecoder(private val context: Context, private val uri: Uri) : AutoCloseable {

    data class OutputFormat(
        val sampleRate: Int,
        val channelCount: Int,
        val durationUs: Long,
        val pcmEncoding: Int,
        val mime: String,
    )

    interface Sink {
        /** @return frames accepted; 0 means "ring full, retry". */
        fun onPcm(samples: FloatArray, sampleOffset: Int, frames: Int): Int

        /** Called on the decoder thread after a seek: flush the ring, then resume. */
        fun onSeekApplied(targetUs: Long, sampleRate: Int)

        /** The codec reached the end of the stream; queued audio may still be playing. */
        fun onCompleted()

        fun onError(message: String)
    }

    private val stopRequested = AtomicBoolean(false)
    private val seekRequestUs = AtomicLong(NO_SEEK)
    private val seekLatch = AtomicReference<CountDownLatch?>(null)

    private var extractor: MediaExtractor? = null
    private var codec: MediaCodec? = null
    private var worker: Thread? = null
    private var pcmBuffer = FloatArray(0)

    var outputFormat: OutputFormat? = null
        private set

    /** Opens the extractor and codec. Blocking; call from a background thread. */
    fun open(): OutputFormat {
        check(extractor == null && codec == null) { "Decoder is already open" }
        val newExtractor = MediaExtractor()
        var newCodec: MediaCodec? = null
        try {
            newExtractor.setDataSource(context, uri, null)
            val trackIndex = (0 until newExtractor.trackCount).firstOrNull { index ->
                newExtractor.getTrackFormat(index).getString(MediaFormat.KEY_MIME)
                    ?.startsWith("audio/") == true
            } ?: throw IllegalArgumentException("The selected file contains no audio track.")

            newExtractor.selectTrack(trackIndex)
            val format = newExtractor.getTrackFormat(trackIndex)
            val mime = format.getString(MediaFormat.KEY_MIME)
                ?: throw IllegalArgumentException("Audio track has no MIME type.")

            newCodec = MediaCodec.createDecoderByType(mime)
            newCodec.configure(format, null, null, 0)
            newCodec.start()

            val result = OutputFormat(
                sampleRate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE),
                channelCount = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT),
                durationUs = if (format.containsKey(MediaFormat.KEY_DURATION)) {
                    format.getLong(MediaFormat.KEY_DURATION)
                } else {
                    0L
                },
                pcmEncoding = if (format.containsKey(MediaFormat.KEY_PCM_ENCODING)) {
                    format.getInteger(MediaFormat.KEY_PCM_ENCODING)
                } else {
                    PcmConverter.ENCODING_PCM_16BIT
                },
                mime = mime,
            )
            extractor = newExtractor
            codec = newCodec
            outputFormat = result
            return result
        } catch (throwable: Throwable) {
            runCatching { newCodec?.release() }
            newExtractor.release()
            throw throwable
        }
    }

    fun start(sink: Sink) {
        check(codec != null) { "Decoder is not open" }
        check(worker == null) { "Decoder is already running" }
        stopRequested.set(false)
        val thread = Thread({ decodeLoop(sink) }, "ClarityPcmDecoder")
        worker = thread
        thread.start()
    }

    /**
     * Requests a seek. When [waitForApply] is true the call blocks until the
     * decoder thread has flushed the ring and repositioned the extractor.
     */
    fun requestSeek(positionUs: Long, waitForApply: Boolean = false): Boolean {
        val latch = if (waitForApply) CountDownLatch(1) else null
        seekLatch.set(latch)
        seekRequestUs.set(if (positionUs > 0) positionUs else 0)
        return latch?.await(SEEK_TIMEOUT_MS, TimeUnit.MILLISECONDS) ?: true
    }

    override fun close() {
        stopRequested.set(true)
        seekLatch.getAndSet(null)?.countDown()
        worker?.let { thread ->
            thread.interrupt()
            runCatching { thread.join(CLOSE_TIMEOUT_MS) }
        }
        worker = null
        runCatching { codec?.stop() }
        runCatching { codec?.release() }
        codec = null
        runCatching { extractor?.release() }
        extractor = null
    }

    private fun decodeLoop(sink: Sink) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
        val codec = codec ?: return
        val extractor = extractor ?: return
        val bufferInfo = MediaCodec.BufferInfo()
        var encoding = outputFormat?.pcmEncoding ?: PcmConverter.ENCODING_PCM_16BIT
        var channelCount = outputFormat?.channelCount ?: 2
        val sampleRate = outputFormat?.sampleRate ?: 48000

        try {
            while (!stopRequested.get()) {
                var endOfStream = false
                var inputDone = false

                while (!stopRequested.get() && !endOfStream) {
                    val target = seekRequestUs.getAndSet(NO_SEEK)
                    if (target != NO_SEEK) {
                        sink.onSeekApplied(target, sampleRate)
                        extractor.seekTo(target, MediaExtractor.SEEK_TO_CLOSEST_SYNC)
                        codec.flush()
                        inputDone = false
                        seekLatch.getAndSet(null)?.countDown()
                    }

                    if (!inputDone) {
                        val inputIndex = codec.dequeueInputBuffer(TIMEOUT_US)
                        if (inputIndex >= 0) {
                            val inputBuffer = codec.getInputBuffer(inputIndex)
                            val size = if (inputBuffer == null) -1 else extractor.readSampleData(inputBuffer, 0)
                            if (size < 0) {
                                codec.queueInputBuffer(inputIndex, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                                inputDone = true
                            } else {
                                codec.queueInputBuffer(inputIndex, 0, size, extractor.sampleTime, 0)
                                extractor.advance()
                            }
                        }
                    }

                    when (val outputIndex = codec.dequeueOutputBuffer(bufferInfo, TIMEOUT_US)) {
                        MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                            val format = codec.outputFormat
                            val newChannels = if (format.containsKey(MediaFormat.KEY_CHANNEL_COUNT)) {
                                format.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                            } else {
                                channelCount
                            }
                            val newRate = if (format.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                                format.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                            } else {
                                sampleRate
                            }
                            if (newChannels != channelCount || newRate != sampleRate) {
                                sink.onError(
                                    "Decoder output format changed to $newRate Hz / $newChannels ch " +
                                        "mid-stream. This build needs a fixed output format.",
                                )
                                return
                            }
                            encoding = if (format.containsKey(MediaFormat.KEY_PCM_ENCODING)) {
                                format.getInteger(MediaFormat.KEY_PCM_ENCODING)
                            } else {
                                PcmConverter.ENCODING_PCM_16BIT
                            }
                            channelCount = newChannels
                        }

                        MediaCodec.INFO_TRY_AGAIN_LATER -> Unit

                        else -> if (outputIndex >= 0) {
                            try {
                                if (bufferInfo.size > 0) {
                                    val outputBuffer = codec.getOutputBuffer(outputIndex)
                                    if (outputBuffer != null) {
                                        outputBuffer.position(bufferInfo.offset)
                                        outputBuffer.limit(bufferInfo.offset + bufferInfo.size)
                                        val frames = PcmConverter.frameCount(bufferInfo.size, encoding, channelCount)
                                        val required = frames * channelCount
                                        if (pcmBuffer.size < required) {
                                            pcmBuffer = FloatArray(required)
                                        }
                                        val produced = PcmConverter.convert(
                                            outputBuffer,
                                            encoding,
                                            channelCount,
                                            pcmBuffer,
                                        )
                                        if (produced > 0) {
                                            writeWithBackpressure(sink, pcmBuffer, produced, channelCount)
                                        }
                                    }
                                }
                            } finally {
                                codec.releaseOutputBuffer(outputIndex, false)
                            }
                            if (bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0) {
                                endOfStream = true
                            }
                        }
                    }
                }

                if (stopRequested.get()) {
                    break
                }
                sink.onCompleted()

                // Stay alive so the user can seek again after the stream ended.
                while (!stopRequested.get() && seekRequestUs.get() == NO_SEEK) {
                    Thread.sleep(IDLE_SLEEP_MS)
                }
            }
        } catch (throwable: Throwable) {
            if (!stopRequested.get()) {
                sink.onError(throwable.message ?: throwable.javaClass.simpleName)
            }
        }
    }

    private fun writeWithBackpressure(sink: Sink, samples: FloatArray, frames: Int, channelCount: Int) {
        var offsetFrames = 0
        while (offsetFrames < frames && !stopRequested.get() && seekRequestUs.get() == NO_SEEK) {
            val accepted = sink.onPcm(samples, offsetFrames * channelCount, frames - offsetFrames)
            if (accepted <= 0) {
                Thread.sleep(BACKPRESSURE_SLEEP_MS)
            } else {
                offsetFrames += accepted
            }
        }
    }

    companion object {
        private const val NO_SEEK = -1L
        private const val TIMEOUT_US = 10_000L
        private const val BACKPRESSURE_SLEEP_MS = 2L
        private const val IDLE_SLEEP_MS = 20L
        private const val SEEK_TIMEOUT_MS = 2_000L
        private const val CLOSE_TIMEOUT_MS = 1_500L
    }
}
