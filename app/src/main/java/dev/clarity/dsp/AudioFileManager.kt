package dev.clarity.dsp

import android.content.Context
import android.content.Intent
import android.media.MediaExtractor
import android.media.MediaFormat
import android.net.Uri
import android.provider.OpenableColumns

/**
 * Resolves user-selected audio files from the Storage Access Framework and reads
 * their container metadata. No storage permission is needed: the SAF grant is
 * persisted per URI.
 */
class AudioFileManager(private val context: Context) {

    data class AudioFileInfo(
        val uri: Uri,
        val displayName: String,
        val codecMime: String,
        val sampleRate: Int,
        val channelCount: Int,
        val durationUs: Long,
    )

    fun takePersistableReadPermission(uri: Uri) {
        runCatching {
            context.contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        }
    }

    /** Reads track metadata. Blocking; call from a background thread. */
    fun describe(uri: Uri): AudioFileInfo {
        val extractor = MediaExtractor()
        try {
            extractor.setDataSource(context, uri, null)
            val trackIndex = (0 until extractor.trackCount).firstOrNull { index ->
                extractor.getTrackFormat(index).getString(MediaFormat.KEY_MIME)
                    ?.startsWith("audio/") == true
            } ?: throw IllegalArgumentException("The selected file contains no audio track.")

            val format = extractor.getTrackFormat(trackIndex)
            return AudioFileInfo(
                uri = uri,
                displayName = queryDisplayName(uri),
                codecMime = format.getString(MediaFormat.KEY_MIME) ?: "audio/unknown",
                sampleRate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE),
                channelCount = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT),
                durationUs = if (format.containsKey(MediaFormat.KEY_DURATION)) {
                    format.getLong(MediaFormat.KEY_DURATION)
                } else {
                    0L
                },
            )
        } finally {
            extractor.release()
        }
    }

    private fun queryDisplayName(uri: Uri): String {
        runCatching {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                ?.use { cursor ->
                    if (cursor.moveToFirst()) {
                        val index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                        if (index >= 0) {
                            return cursor.getString(index)
                        }
                    }
                }
        }
        return uri.lastPathSegment ?: "audio"
    }
}
