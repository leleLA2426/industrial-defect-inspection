"""从已完成的实验生成可复核汇总与报告插图。需要 matplotlib 和中文字体。"""
import csv
import sys
from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

root = Path(__file__).resolve().parents[1]
dst = root / "docs/results"
dst.mkdir(exist_ok=True)


def rows(file):
    with Path(file).open(encoding="utf-8-sig") as f:
        return list(csv.DictReader(f))


def save(file, data):
    with (dst / file).open("w", encoding="utf-8", newline="") as f:
        out = csv.DictWriter(f, fieldnames=list(data[0]), lineterminator="\n")
        out.writeheader()
        out.writerows(data)


metrics = rows(sys.argv[1])
summaries = []
for folder in sys.argv[2:]:
    summary = rows(Path(folder) / "summary.csv")
    frames = rows(Path(folder) / "frames.csv")
    for record in summary:
        record["model"] = Path(record["model"]).name
        batch = [r for r in frames if r["run"] == record["run"]]
        if len(batch) != 360 or sum(r["status"] == "dropped" for r in batch) != int(record["dropped"]):
            raise ValueError(record)
        times = sorted(float(r["latency_ms"]) for r in batch if r["status"] == "processed")
        if abs(times[(95*len(times)+99)//100-1] - float(record["p95_ms"])) > .0001:
            raise ValueError("P95")
    summaries.extend(summary)
perf = {item["run"]: item for item in summaries}
overall = [item for item in metrics if item["class"] == "all"]
for m in overall:
    if int(m["tp"]) + int(m["fp"]) != int(perf[m["run"]]["boxes"]) or int(m["tp"]) + int(m["fn"]) != 854:
        raise ValueError("Mismatch: " + m["run"])
save("neu-performance.csv", summaries)
save("neu-accuracy.csv", metrics)

plt.rcParams.update({"font.sans-serif": ["Microsoft YaHei", "Noto Sans CJK SC", "SimHei"],
                     "font.size": 11, "axes.spines.top": False, "axes.spines.right": False,
                     "axes.spines.left": False, "axes.edgecolor": "#bdc9d6",
                     "text.color": "#16314d", "xtick.color": "#48617b", "ytick.color": "#48617b"})
fig, axes = plt.subplots(1, 2, figsize=(10.2, 3.35), layout="constrained")
for ax, title, items, labels, key, scale, color in [
    (axes[0], "全量处理吞吐量（帧/秒）", ["cpu1","cpu2","cpu4","cpu8"],
     ["1 线程","2 线程","4 线程","8 线程"], "throughput_fps", 1, "#2066c1"),
    (axes[1], "4 线程实时丢帧率（%）", ["fps8","fps15","fps30","fps60"],
     ["8 FPS","15 FPS","30 FPS","60 FPS"], "drop_rate", 100, "#d45936")]:
    ax.set_title(title, loc="left", pad=13)
    bars = ax.bar(labels, [float(perf[k][key])*scale for k in items], width=.57, color=color)
    ax.bar_label(bars, fmt="%.1f", padding=3)
    ax.set_ylim(0, max(b.get_height() for b in bars) * 1.21)
    ax.set_axisbelow(True)
    ax.grid(axis="y", color="#e6edf3")
fig.savefig(dst / "neu-speed.png", dpi=200)
fig, ax = plt.subplots(figsize=(10.2, 3.6), layout="constrained")
for i, (key, label, color) in enumerate([("precision","精确率","#2066c1"),
                                       ("recall","召回率","#078372"),("ap50","mAP50","#b96b14")]):
    bars = ax.bar([k + .23*(i-1) for k in range(4)], [float(m[key])*100 for m in overall],
                  width=.215, label=label, color=color)
    ax.bar_label(bars, fmt="%.1f", padding=3, fontsize=10)
ax.set_xticks(range(4), ["原始图像","高斯噪声 σ=12","暗光 0.85×−35","水平模糊 9 px"])
ax.legend(ncols=3, frameon=False, loc="upper right", bbox_to_anchor=(1.01,1.18))
ax.set_title("缺陷检测指标（%）", loc="left", pad=14)
ax.set_ylim(0, 102)
ax.set_axisbelow(True)
ax.grid(axis="y", color="#e6edf3")
fig.savefig(dst / "neu-quality.png", dpi=200)
