"""Sample the running spatial mode using only the diagnostic endpoint."""
import argparse
import json
import statistics
import time
import urllib.request

parser = argparse.ArgumentParser()
parser.add_argument("origin", help="e.g. http://192.168.0.130")
parser.add_argument("--seconds", type=int, default=30)
args = parser.parse_args()
if args.seconds < 1:
    parser.error("choose at least one second")
url = args.origin.rstrip("/") + "/xyz-state"
samples = []
for i in range(args.seconds + 1):
    if i:
        time.sleep(1)
    with urllib.request.urlopen(url, timeout=5) as response:
        samples.append(json.load(response))
first, last = samples[0], samples[-1]
elapsed = (last["uptimeMs"] - first["uptimeMs"]) % (1 << 32)
frames = (last["frames"] - first["frames"]) % (1 << 32)
print(json.dumps({
    "pixels": last["pixels"], "valid": last["valid"],
    "firmwareBytes": last["firmware"], "otaSlotBytes": last["otaSlot"],
    "freeFilesystemBytes": last["fsFree"], "freeHeapBytes": last["heap"],
    "minimumHeapSinceBoot": last["minHeap"], "frames": frames,
    "observedFPS": round(1000 * frames / elapsed, 2) if elapsed else None,
    "medianSampledRenderAndShowUs": statistics.median(s["frameUs"] for s in samples) if frames else None,
}, indent=2))
