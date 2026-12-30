package dev.clarity.dsp

import android.app.Application
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import dev.clarity.dsp.AudioController.PlayerState
import kotlinx.coroutines.flow.StateFlow

/** Keeps playback alive across configuration changes. */
class PlayerViewModel(application: Application) : AndroidViewModel(application) {

    private val controller = AudioController(application)

    val state: StateFlow<PlayerState> = controller.state
    val analysis: StateFlow<AnalysisRepository.Snapshot> = controller.analysis.snapshot

    fun openFile(uri: Uri) = controller.openFile(uri)

    fun togglePlayPause() = controller.togglePlayPause()

    fun seekTo(positionUs: Long) = controller.seekTo(positionUs)

    fun setGain(gain: Float) = controller.setGain(gain)

    override fun onCleared() {
        controller.close()
    }
}
