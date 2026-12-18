"""Exercise Lua discovery and replay through the local Effect Studio server."""
import json
import math
import struct
import threading
import unittest
import urllib.request
from http.server import ThreadingHTTPServer

import run


class LuaReplayTest(unittest.TestCase):
    def test_catalog_and_render(self):
        with ThreadingHTTPServer(("127.0.0.1", 0), run.Player) as server:
            server.url = f"http://127.0.0.1:{server.server_port}"
            server.exe = run.LUA
            server.status = {}
            run.refresh(server, run.source_times(True), False)
            self.assertFalse(server.status["error"])
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                with urllib.request.urlopen(server.url + "/controls") as response:
                    modes = json.load(response)
                ids = {m["file"]: i for i, m in enumerate(modes) if "file" in m}
                segments = ids["rotating-segments.lua"]
                audio = ids["audio-amplitude.lua"]
                self.assertEqual(modes[segments]["meta"]["lua:reverse"]["kind"], "toggle")
                self.assertTrue(modes[audio]["audio"])

                def render(mode, music=False, **settings):
                    body = bytearray([mode, 0, 30, 0 if music else 2])
                    for key, _, _, value in modes[mode]["fields"]:
                        body.extend(struct.pack("<i", settings.get(key, value)))
                    for i in range(16000):
                        word = int(5000 * math.sin(.1 * i)) << 8 if music else 0
                        body.extend(struct.pack("<i", word))
                    request = urllib.request.Request(server.url + "/render", data=body,
                                                     headers={"Origin": server.url,
                                                              "Content-Type": "application/octet-stream"})
                    with urllib.request.urlopen(request, timeout=10) as response:
                        data = response.read()
                    self.assertEqual(len(data), 6000 + 1532*30)
                    return b"".join(data[i+32:i+1532] for i in range(6000, len(data), 1532))

                self.assertEqual(render(segments), render(33))
                self.assertNotEqual(render(segments, **{"lua:pairs": 4}), render(segments))
                self.assertFalse(any(render(audio)))
                self.assertTrue(any(render(audio, True)))
            finally:
                server.shutdown()


if __name__ == "__main__":
    unittest.main()
