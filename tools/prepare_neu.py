"""下载固定版本，核对 SHA-256 后只提取可配对的测试图和标注。仅需 Python 3.9+。"""
import hashlib
import shutil
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data/neu"
MODEL = ROOT / "models/neu-steel.onnx"
CLASSES = "crazing inclusion patches pitted_surface rolled-in_scale scratches".split()


def ensure(path, url, digest):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path if path.exists() else path.with_suffix(".part")
    if not path.exists():
        subprocess.run(["curl", "-fLsS", "--retry", "3", url, "-o", str(tmp)], check=True)
    if hashlib.sha256(tmp.read_bytes()).hexdigest() != digest:
        raise ValueError(f"SHA-256 mismatch: {tmp}")
    if tmp != path:
        tmp.replace(path)


def main():
    ensure(MODEL, "https://huggingface.co/Aarun-1/defect-detector-neu-det/resolve/"
           "205f2c49543d2a5892a7cd78f9e7019b0ec175a7/best.onnx",
           "19049183d2d503cfcd6eff633ea53ff2aab54584573c83083c77655663c01947")
    archive = DATA / "archive.zip"
    ensure(archive, "https://www.kaggle.com/api/v1/datasets/download/kaustubhdikshit/neu-surface-defect-database",
           "2ccaff85d88567c52708c2f9dc4dec10cff8650749df2984f03b38716998460f")
    images, labels = DATA / "images", DATA / "labels"
    for directory in (images, labels):
        directory.mkdir(parents=True, exist_ok=True)
    boxes = 0
    with ZipFile(archive) as z:
        files = [n for n in z.namelist() if n.startswith("NEU-DET/validation/")]
        annotations = {Path(n).stem: n for n in files if n.endswith(".xml")}
        photos = {Path(n).stem: n for n in files if n.endswith(".jpg")}
        if len(photos) != 360 or annotations.keys() - photos.keys() != {"crazing_240"}:
            raise ValueError("Unexpected split")
        for name, jpg in sorted(photos.items()):
            xml = z.read(annotations[name])
            root = ET.fromstring(xml)
            for obj in root.findall("object"):
                if obj.findtext("name") not in CLASSES:
                    raise ValueError(name)
                boxes += 1
            (images / (name + ".jpg")).write_bytes(z.read(jpg))
            (labels / (name + ".xml")).write_bytes(xml)
    if boxes != 854 or set(p.stem for p in images.iterdir()) != set(photos):
        raise ValueError("Check images and labels in data/neu")
    print("NEU-DET validation: 360 images, 854 boxes. Skipped unmatched crazing_240.xml.")
    release = ROOT / "build-desktop/Release/models"
    if release.is_dir():
        shutil.copy2(MODEL, release / MODEL.name)
        shutil.copytree(images, release.parent / "data/neu/images", dirs_exist_ok=True)


if __name__ == "__main__":
    main()
