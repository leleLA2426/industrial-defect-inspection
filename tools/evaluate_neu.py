"""在原图坐标计算类别 AP 和固定工作点的微平均 P/R，仅需标准库。"""
import csv
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path
from prepare_neu import DATA, CLASSES

RUNS = ("cpu4", "noise", "dark", "blur")


def area(b):
    return max(0, b[2] - b[0]) * max(0, b[3] - b[1])


def overlap(a, b):
    common = area((max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])))
    return common / (area(a) + area(b) - common)


def match(truth, predictions, limit):
    """单类、单 IoU 门槛。按置信度降序，一对一匹配同图尚未占用的真值。"""
    used = set()
    total = sum(map(len, truth.values()))
    if not total:
        raise ValueError("No annotations")
    points = []
    tp = fp = 0
    for rank, (score, image, box) in enumerate(sorted(predictions, key=lambda r: -r[0]), 1):
        best, index = max(((overlap(box, gt), i) for i, gt in enumerate(truth.get(image, []))
                           if (image, i) not in used), default=(0, -1))
        hit = best >= limit
        if hit:
            used.add((image, index))
        if score >= 0.25:
            tp += int(hit)
            fp += int(not hit)
        points.append((len(used) / total, len(used) / rank))
    # 对 0, 0.01, ..., 1.00 处的插值精确率取平均，未达到的召回水平贡献零。
    ap = sum(max((p for r, p in points if r >= k / 100), default=0) for k in range(101)) / 101
    return tp, fp, total - tp, ap


def read(path):
    truth = [defaultdict(list) for _ in CLASSES]
    files = set()
    for photo in sorted((DATA / "images").glob("*.jpg")):
        files.add(photo.name)
        xml = ET.parse(DATA / "labels" / (photo.stem + ".xml"))
        for obj in xml.findall("object"):
            # Pascal VOC 1-based 闭区间转为 OpenCV 0-based 左闭右开区间。保留 difficult 框。
            x, y, u, v = (int(obj.findtext("bndbox/" + k)) for k in ("xmin", "ymin", "xmax", "ymax"))
            truth[CLASSES.index(obj.findtext("name"))][photo.name].append((x - 1, y - 1, u, v))
    if len(files) != 360 or sum(len(v) for c in truth for v in c.values()) != 854:
        raise ValueError("Invalid ground truth")
    predictions = {run: [[] for _ in CLASSES] for run in RUNS}
    seen = {run: set() for run in RUNS}
    with path.open(encoding="utf-8") as f:
        for row in csv.DictReader(f, delimiter="\t"):
            name, image = row["run"], row["image"]
            label = int(row["class"])
            if label == -1 and image not in seen[name]:
                seen[name].add(image)
                continue
            score = float(row["score"])
            box = tuple(int(row[k]) for k in ("x1", "y1", "x2", "y2"))
            if not (image in seen[name] and 0 <= label < len(CLASSES) and 0 <= score <= 1 and area(box)):
                raise ValueError(row)
            predictions[name][label].append((score, image, box))
    if any(items != files for items in seen.values()):
        raise ValueError("Missing or extra frames")
    return truth, predictions


def metrics(tp, fp, fn, ap50, mean_ap):
    return [tp, fp, fn, round(tp / max(1, tp + fp), 6), round(tp / (tp + fn), 6),
            round(ap50, 6), round(mean_ap, 6)]


def evaluate(source, target):
    truth, predictions = read(source)
    with target.open("w", newline="", encoding="utf-8") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["run", "class", "tp", "fp", "fn", "precision", "recall", "ap50", "ap50_95"])
        for run in RUNS:
            sums = [0, 0, 0, 0., 0.]
            for label, gt, pred in zip(CLASSES, truth, predictions[run]):
                tp, fp, fn, ap50 = match(gt, pred, .5)
                mean_ap = (ap50 + sum(match(gt, pred, k / 100)[3] for k in range(55, 96, 5))) / 10
                vals = (tp, fp, fn, ap50, mean_ap)
                writer.writerow([run, label, *metrics(*vals)])
                sums = [a + b for a, b in zip(sums, vals)]
            # P/R 按框汇总，mAP 按类别等权平均。
            result = metrics(*sums[:3], sums[3] / len(CLASSES), sums[4] / len(CLASSES))
            print(run, result)
            writer.writerow([run, "all", *result])


if __name__ == "__main__":
    evaluate(Path(sys.argv[1]), Path(sys.argv[2]))
