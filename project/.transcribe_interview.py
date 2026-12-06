from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parent
library = root / ".transcription_lib"
model_cache = root / ".transcription_model"
audio = Path(r"C:\Users\Ovarl\Desktop\Interview. Full version (1).mp3")
output = root / "interview_transcript_en.txt"

if not audio.is_file():
    raise SystemExit(f"Audio file not found: {audio}")

sys.path.insert(0, str(library))
if not (library / "faster_whisper" / "__init__.py").is_file():
    subprocess.check_call([
        sys.executable, "-m", "pip", "install", "--target", str(library), "faster-whisper"
    ])
    sys.path.insert(0, str(library))

from faster_whisper import WhisperModel

model = WhisperModel("small.en", device="cpu", compute_type="int8", download_root=str(model_cache))
segments, info = model.transcribe(str(audio), language="en", beam_size=5, vad_filter=True)
with output.open("w", encoding="utf-8") as transcript:
    for segment in segments:
        transcript.write(f"[{segment.start:07.2f}-{segment.end:07.2f}] {segment.text.strip()}\n")
print(f"Language: {info.language}; duration: {info.duration:.1f} seconds")
print(f"Transcript saved to: {output}")
