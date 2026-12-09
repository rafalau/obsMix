#!/usr/bin/env python3
"""Short test clips (colour bars that move, a tone) in the main video formats, for the selftest group "formats":

    python scripts/make-format-samples.py <ffmpeg> <folder>
    OBSMIX_SELFTEST_ONLY=formats OBSMIX_SELFTEST_FORMATS=<folder> obsmix --selftest <video1> <video2>

A format this ffmpeg cannot write is left out and said so. Real files (a phone's) can be put in the folder too."""
import os
import subprocess
import sys

AAC = ["-c:a", "aac"]
PCM = ["-c:a", "pcm_s16le"]
# The tags go on the frames (as options only they were lost, and the clip was not HDR at all).
HLG = ["-vf", "setparams=colorspace=bt2020nc:color_primaries=bt2020:color_trc=arib-std-b67"]
PQ = ["-vf", "setparams=colorspace=bt2020nc:color_primaries=bt2020:color_trc=smpte2084"]


def x264(fmt="yuv420p"):
    return ["-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", fmt]


def x265(fmt="yuv420p", *extra):
    return ["-c:v", "libx265", "-preset", "ultrafast", "-pix_fmt", fmt, "-tag:v", "hvc1", "-x265-params", "log-level=error", *extra]


FORMATS = {
    "h264.mp4": x264() + AAC,
    "h264.m4v": x264() + AAC,
    "h264.mov": x264() + PCM,
    "h264-422-10.mov": x264("yuv422p10le") + AAC,
    "h264-444.mp4": x264("yuv444p") + AAC,
    "h264-ac3.mkv": x264() + ["-c:a", "ac3"],
    "h264-ac3.m2ts": x264() + ["-c:a", "ac3"],
    "h264.ts": x264() + AAC,
    "h264.flv": x264() + AAC,
    "h264.3gp": x264() + AAC,
    "hevc.mp4": x265() + AAC,
    "hevc-10-sdr.mov": x265("yuv420p10le") + AAC,
    "hevc-10-hlg.mov": x265("yuv420p10le", *HLG) + AAC,
    "hevc-10-pq.mp4": x265("yuv420p10le", *PQ) + AAC,
    "hevc-422-10.mov": x265("yuv422p10le") + AAC,
    "prores-422.mov": ["-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le"] + PCM,
    "prores-422-hlg.mov": ["-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le", *HLG] + PCM,
    "prores-4444.mov": ["-c:v", "prores_ks", "-profile:v", "4", "-pix_fmt", "yuva444p10le"] + PCM,
    "dnxhr.mov": ["-c:v", "dnxhd", "-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p"] + PCM,
    "dnxhd.mxf": ["-c:v", "dnxhd", "-b:v", "145M", "-pix_fmt", "yuv422p"] + PCM,
    "cineform.mov": ["-c:v", "cfhd", "-pix_fmt", "yuv422p10le"] + PCM,
    "animation.mov": ["-c:v", "qtrle", "-pix_fmt", "argb"] + PCM,
    "mjpeg.avi": ["-c:v", "mjpeg", "-q:v", "3", "-pix_fmt", "yuvj420p"] + PCM,
    "mjpeg-422.mov": ["-c:v", "mjpeg", "-q:v", "3", "-pix_fmt", "yuvj422p"] + PCM,
    "xvid.avi": ["-c:v", "mpeg4", "-vtag", "xvid", "-q:v", "3"] + ["-c:a", "mp3"],
    "mpeg2.mpg": ["-c:v", "mpeg2video", "-q:v", "3"] + ["-c:a", "mp2"],
    "mpeg2-422.mxf": ["-c:v", "mpeg2video", "-q:v", "3", "-pix_fmt", "yuv422p"] + PCM,
    "mpeg2.vob": ["-c:v", "mpeg2video", "-q:v", "3"] + ["-c:a", "ac3"],
    "wmv.wmv": ["-c:v", "wmv2", "-q:v", "3"] + ["-c:a", "wmav2"],
    "vp8.webm": ["-c:v", "libvpx", "-deadline", "realtime", "-b:v", "6M"] + ["-c:a", "libvorbis"],
    "vp9.webm": ["-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8", "-b:v", "6M"] + ["-c:a", "libopus"],
    "vp9-alpha.webm": ["-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8", "-b:v", "6M", "-pix_fmt", "yuva420p"] + ["-c:a", "libopus"],
    "av1.mp4": ["-c:v", "libaom-av1", "-cpu-used", "8", "-usage", "realtime", "-b:v", "6M"] + AAC,
    "av1-10.mkv": ["-c:v", "libaom-av1", "-cpu-used", "8", "-usage", "realtime", "-b:v", "6M", "-pix_fmt", "yuv420p10le"] + ["-c:a", "libopus"],
    "theora.ogv": ["-c:v", "libtheora", "-q:v", "7"] + ["-c:a", "libvorbis"],
    "dv.dv": ["-s", "720x480", "-r", "30000/1001", "-c:v", "dvvideo", "-pix_fmt", "yuv411p"] + PCM,
}


def main():
    ffmpeg, folder = sys.argv[1], sys.argv[2]
    os.makedirs(folder, exist_ok=True)
    for name, codec in FORMATS.items():
        out = os.path.join(folder, name)
        command = [ffmpeg, "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=1920x1080:rate=30000/1001", "-f", "lavfi", "-i",
                   "sine=frequency=1000:sample_rate=48000", "-t", "6", "-ac", "2", *codec, out]
        done = subprocess.run(command, capture_output=True, text=True, errors="replace")
        if done.returncode:
            if os.path.exists(out):
                os.remove(out)
            print(f"left out {name}: {done.stderr.strip().splitlines()[-1] if done.stderr.strip() else '?'}")
    # Copies of the first ones: a phone held upright (the file says how to turn it), a TS whose clock starts at 10 h.
    for name, source, before, after in (("turned-90.mp4", "h264.mp4", ["-display_rotation", "90"], []),
                                        ("h264-clock-10h.ts", "h264.ts", [], ["-output_ts_offset", "36000"])):
        subprocess.run([ffmpeg, "-y", "-v", "error", *before, "-i", os.path.join(folder, source), "-c", "copy", *after,
                        os.path.join(folder, name)], check=False)
    print(len(os.listdir(folder)), "files in", folder)


if __name__ == "__main__":
    main()
