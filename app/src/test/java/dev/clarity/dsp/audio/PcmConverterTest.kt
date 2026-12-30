package dev.clarity.dsp.audio

import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class PcmConverterTest {

    private fun shortBuffer(vararg values: Short): ByteBuffer =
        ByteBuffer.allocate(values.size * 2).order(ByteOrder.LITTLE_ENDIAN).apply {
            values.forEach { putShort(it) }
            flip()
        }

    @Test
    fun `frame count accounts for encoding and channels`() {
        assertEquals(4, PcmConverter.frameCount(16, PcmConverter.ENCODING_PCM_16BIT, 2))
        assertEquals(4, PcmConverter.frameCount(16, PcmConverter.ENCODING_PCM_8BIT, 4))
        assertEquals(3, PcmConverter.frameCount(18, PcmConverter.ENCODING_PCM_24BIT, 2))
        assertEquals(2, PcmConverter.frameCount(16, PcmConverter.ENCODING_PCM_FLOAT, 2))
    }

    @Test
    fun `rejects unknown encodings`() {
        assertThrows(IllegalArgumentException::class.java) {
            PcmConverter.bytesPerSample(99)
        }
    }

    @Test
    fun `converts 16 bit PCM to normalised floats`() {
        val source = shortBuffer(0, Short.MAX_VALUE, Short.MIN_VALUE, -16384)
        val destination = FloatArray(4)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_16BIT, 2, destination)

        assertEquals(2, frames)
        assertEquals(0.0f, destination[0], 1e-7f)
        assertEquals(32767f / 32768f, destination[1], 1e-7f)
        assertEquals(-1.0f, destination[2], 1e-7f)
        assertEquals(-0.5f, destination[3], 1e-7f)
    }

    @Test
    fun `converts 24 bit packed PCM with sign extension`() {
        val source = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN)
        source.put(byteArrayOf(0xFF.toByte(), 0xFF.toByte(), 0x7F)) // +8388607
        source.put(byteArrayOf(0x00, 0x00, 0x80.toByte())) // -8388608
        source.put(byteArrayOf(0x00, 0x00, 0x00)) // 0
        source.put(byteArrayOf(0x00, 0x00, 0x40)) // +4194304
        source.flip()

        val destination = FloatArray(4)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_24BIT, 2, destination)

        assertEquals(2, frames)
        assertEquals(8388607f / 8388608f, destination[0], 1e-7f)
        assertEquals(-1.0f, destination[1], 1e-7f)
        assertEquals(0.0f, destination[2], 1e-7f)
        assertEquals(0.5f, destination[3], 1e-7f)
    }

    @Test
    fun `passes float PCM through unchanged`() {
        val source = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
        source.putFloat(0.25f).putFloat(-0.75f).putFloat(0.0f).putFloat(1.0f)
        source.flip()

        val destination = FloatArray(4)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_FLOAT, 2, destination)

        assertEquals(2, frames)
        assertEquals(0.25f, destination[0], 0f)
        assertEquals(-0.75f, destination[1], 0f)
        assertEquals(0.0f, destination[2], 0f)
        assertEquals(1.0f, destination[3], 0f)
    }

    @Test
    fun `converts 8 bit unsigned PCM around the 128 bias`() {
        val source = ByteBuffer.allocate(4).apply {
            put(0.toByte())
            put(128.toByte())
            put(255.toByte())
            put(192.toByte())
            flip()
        }
        val destination = FloatArray(4)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_8BIT, 2, destination)

        assertEquals(2, frames)
        assertEquals(-1.0f, destination[0], 0f)
        assertEquals(0.0f, destination[1], 0f)
        assertEquals(127f / 128f, destination[2], 1e-7f)
        assertEquals(0.5f, destination[3], 0f)
    }

    @Test
    fun `converts 32 bit integer PCM`() {
        val source = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(Int.MAX_VALUE)
            putInt(Int.MIN_VALUE)
            flip()
        }
        val destination = FloatArray(2)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_32BIT, 2, destination)

        assertEquals(1, frames)
        assertEquals(Int.MAX_VALUE / 2147483648.0f, destination[0], 1e-7f)
        assertEquals(-1.0f, destination[1], 0f)
    }

    @Test
    fun `honours the readable region of the source buffer`() {
        val source = shortBuffer(1000, 2000, 3000, 4000)
        source.position(2)
        source.limit(6)

        val destination = FloatArray(4)
        val frames = PcmConverter.convert(source, PcmConverter.ENCODING_PCM_16BIT, 1, destination)

        assertEquals(2, frames)
        assertEquals(2000f / 32768f, destination[0], 1e-7f)
        assertEquals(3000f / 32768f, destination[1], 1e-7f)
    }
}
