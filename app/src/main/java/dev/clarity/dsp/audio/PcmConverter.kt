package dev.clarity.dsp.audio

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Converts MediaCodec PCM output into interleaved Float32 in [-1, 1].
 *
 * Pure Kotlin on purpose: the conversion is the most error-prone part of the
 * decode path and is covered by JVM unit tests without an Android device.
 * Android ABIs are little-endian, which is what the byte layouts below assume.
 */
object PcmConverter {

    const val ENCODING_PCM_8BIT = 3
    const val ENCODING_PCM_16BIT = 2
    const val ENCODING_PCM_24BIT = 21
    const val ENCODING_PCM_32BIT = 22
    const val ENCODING_PCM_FLOAT = 4

    fun bytesPerSample(encoding: Int): Int = when (encoding) {
        ENCODING_PCM_8BIT -> 1
        ENCODING_PCM_16BIT -> 2
        ENCODING_PCM_24BIT -> 3
        ENCODING_PCM_32BIT, ENCODING_PCM_FLOAT -> 4
        else -> throw IllegalArgumentException("Unsupported PCM encoding: $encoding")
    }

    fun frameCount(byteCount: Int, encoding: Int, channelCount: Int): Int {
        require(channelCount > 0) { "channelCount must be positive" }
        return byteCount / (bytesPerSample(encoding) * channelCount)
    }

    /**
     * Converts the readable region of [source] (position..limit) into
     * [destination], returning the number of frames written.
     */
    fun convert(source: ByteBuffer, encoding: Int, channelCount: Int, destination: FloatArray): Int {
        require(channelCount > 0) { "channelCount must be positive" }
        val buffer = source.duplicate().order(ByteOrder.LITTLE_ENDIAN)
        val bytesPerSample = bytesPerSample(encoding)
        val frames = buffer.remaining() / (bytesPerSample * channelCount)
        val samples = frames * channelCount
        require(destination.size >= samples) { "destination too small: ${destination.size} < $samples" }

        when (encoding) {
            ENCODING_PCM_FLOAT -> {
                val view = buffer.asFloatBuffer()
                for (index in 0 until samples) {
                    destination[index] = view.get(index)
                }
            }

            ENCODING_PCM_16BIT -> {
                val view = buffer.asShortBuffer()
                for (index in 0 until samples) {
                    destination[index] = view.get(index) / 32768.0f
                }
            }

            ENCODING_PCM_32BIT -> {
                val view = buffer.asIntBuffer()
                for (index in 0 until samples) {
                    destination[index] = (view.get(index) / 2147483648.0).toFloat()
                }
            }

            ENCODING_PCM_24BIT -> {
                for (index in 0 until samples) {
                    val offset = index * 3
                    var value = (buffer.get(offset).toInt() and 0xFF) or
                        ((buffer.get(offset + 1).toInt() and 0xFF) shl 8) or
                        ((buffer.get(offset + 2).toInt() and 0xFF) shl 16)
                    if (value and 0x800000 != 0) {
                        value = value or -0x1000000
                    }
                    destination[index] = value / 8388608.0f
                }
            }

            ENCODING_PCM_8BIT -> {
                for (index in 0 until samples) {
                    val value = (buffer.get(index).toInt() and 0xFF) - 128
                    destination[index] = value / 128.0f
                }
            }

            else -> throw IllegalArgumentException("Unsupported PCM encoding: $encoding")
        }
        return frames
    }
}
