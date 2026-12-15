# Recording the tree microphone

Install both the ProS3 firmware and its LittleFS image. On the same trusted Wi-Fi network, open **Audio monitor → Record audio** or go directly to `/record` on the tree.

1. Tap **Record**. Keep the tab in front and the screen awake.
2. Play the test material. For replay comparisons, include a few seconds of room sound before and after the song. Note the volume and the selected tree settings separately.
3. Tap **Stop**, wait for the remaining blocks to arrive, then select **Download WAV**. Save the file before leaving the page or recording another take.

The page can play the recording back. The unprocessed mic signal may sound quiet. Keep the original WAV for testing so gain, noise filtering and beat detection can be rerun on the same input.

**Privacy** — Anyone who can reach the tree on the LAN can record nearby sound. There is no login or encryption. The recorder checks the browser origin to block requests from other sites. That check cannot authenticate local clients. Keep the controller off public networks and tell people nearby before recording. Opening the page alone does not start capture.

## Format and buffering

The browser receives mono signed 24-bit PCM at 16,000 samples per second, before gain, DC removal or noise gating. Each 32 ms block contains 512 samples. The recorder discards only the low padding byte of each 32-bit I2S word. The payload is 48,000 bytes per second, about 2.88 MB per minute. Takes stop at 10 minutes (28.8 MB plus the WAV header).

The audio task writes to a bounded ring. The ProS3 uses 96 KiB of PSRAM for 2.048 seconds of audio when available. An internal 12 KiB fallback covers 256 ms. The page displays the buffer duration. Network transfers run on the AsyncTCP task. The browser holds the take in memory and adds the WAV header. The ESP32 does not write recordings to flash.

One recorder connection owns the stream at a time. The browser requests up to four blocks per reply over a dedicated binary WebSocket. Stop drains the queue. If the ring fills or I2S reports a gap, the recorder ends the take at the last complete block. If the connection breaks, only audio already received in the tab can be saved. These files have `-partial.wav` in their name. For timing comparisons, record a fresh take after resolving the interruption.

## Device check

Run Music Reactor while recording a known click track. Check the live audio monitor in another tab for the audio hop rate (nominally 31.25 Hz) and CPU time. Compare with recording off. Check the WAV for missing clicks, then repeat with conversation or footsteps. A desktop test cannot measure actual Wi-Fi contention, I2S gaps or the room acoustics.
