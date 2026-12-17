# Recording the tree microphone

Install both the ProS3 firmware and its LittleFS image. On the same trusted Wi-Fi network, open **Audio monitor → Record audio** or go directly to `/record` on the tree.

1. Tap **Record**. Keep the tab in front and the screen awake.
2. Play the test material. For replay comparisons, include a few seconds of room sound before and after the song. Note the volume and the selected tree settings separately.
3. Tap **Stop**, wait for the remaining blocks to arrive, then select **Download WAV**. Save the file before leaving the page or recording another take.

The page can play the recording back. The unprocessed mic signal may sound quiet. Keep the original WAV for testing so gain, noise filtering and beat detection can be rerun on the same input.

**Privacy** — Anyone who can reach the tree on the LAN can record nearby sound. There is no login or encryption. The recorder checks the browser origin to block requests from other sites. That check cannot authenticate local clients. Keep the controller off public networks and tell people nearby before recording. Opening the page alone does not start capture.

## Format and buffering

The browser receives mono signed 24-bit PCM at 16,000 samples per second, before gain, DC removal or noise gating. Each 32 ms block contains 512 samples. The recorder discards only the low padding byte of each 32-bit I2S word. The payload is 48,000 bytes per second, about 2.88 MB per minute. Takes stop at 10 minutes (28.8 MB plus the WAV header).

The audio task writes to a bounded ring. The ProS3 chooses a buffer at the first recording based on available PSRAM, using up to half of the free space and at most 3 MiB (65.54 seconds). An internal 12 KiB fallback covers 256 ms. The ESP32 does not write recordings to flash.

The recorder shows **queued seconds / capacity**. For example, `0.10 / 16.38 s buffer` means about a tenth of a second of audio was still waiting on the tree after the last packet. Brief increases are normal. If the first number keeps climbing, stop and let the queue drain. Try moving closer to the access point before another take.

One recorder connection owns the stream at a time. The browser can have four requests in flight to keep Wi-Fi busy during round trips. The controller temporarily disables Wi-Fi modem sleep, including while it drains buffered audio. Each binary reply fits the configured TCP send buffer. For blocks where all samples fit in 16 signed bits, the controller skips the redundant high byte and the browser reconstructs it exactly. Samples outside that range retain all three bytes on the wire.

Stop drains the queue. If the ring fills, I2S reports a gap, or requests pause for four seconds, capture ends. If the connection breaks, only audio already received in the tab can be saved. Interrupted files have `-partial.wav` in their name. For timing comparisons, record a fresh take after resolving the interruption.

## Device check

Run Music Reactor while recording a known click track. Check the live audio monitor in another tab for the audio hop rate (nominally 31.25 Hz) and CPU time. Compare with recording off. Check the WAV for missing clicks, then repeat with conversation or footsteps. A desktop test cannot measure actual Wi-Fi contention, I2S gaps or the room acoustics.

## Replay a take on desktop

Open the downloaded WAV in [Effect Studio](../simulator/README.md) to compare lighting settings, loop sections and inspect the timing of beat detections and show cues. The simulator also includes a demo for testing before you record.
