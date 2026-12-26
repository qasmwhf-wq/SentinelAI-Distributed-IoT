"""Sentinel AI — Step 22: AI-assisted synthetic dataset generation.

Educational simulation only. Thresholds are assignment-specific labeling
rules, not real battery operating limits or safety guidance.

Run in Python or Google Colab: python generate_sentinelai_dataset.py
Outputs the CSV, distribution chart, and a concise validation summary.
"""
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib.pyplot as plt

# Step 22.4 — feature contract and labeling rules
SEED = 42
FEATURES = ["battery_temp", "voltage", "current", "humidity", "ambient_temp"]
CLASS_NAMES = {
    0: "NORMAL",
    1: "LOW_VOLTAGE",
    2: "HIGH_VOLTAGE",
    3: "OVERCURRENT",
    4: "THERMAL_STRESS",
    5: "ENVIRONMENTAL_STRESS",
    6: "MULTIPLE_FAULTS",
}
LIMITS = {
    "battery_temp": (-55, 125),
    "voltage": (0, 15),
    "current": (0, 20),
    "humidity": (0, 100),
    "ambient_temp": (-40, 80),
}
SAMPLES_PER_CLASS = 2000
OUTPUT = Path.cwd()


def fault_flags(frame):
    """Five Boolean fault categories; temperatures compared to 0.01 C."""
    tb = frame["battery_temp"].to_numpy()
    v = frame["voltage"].to_numpy()
    i = frame["current"].to_numpy()
    rh = frame["humidity"].to_numpy()
    ta = frame["ambient_temp"].to_numpy()

    # Compare the signed temperature difference at the stored precision.
    delta = np.rint(tb * 100).astype(np.int64) - np.rint(ta * 100).astype(np.int64)
    return np.column_stack([
        v < 11.00,
        v > 14.20,
        i >= 15.00,
        (tb >= 60.00) | (delta >= 2500),
        (rh >= 85.00) | (ta >= 45.00),
    ])


def assign_labels(frame):
    """0: no active category; 1..5: one; 6: at least two."""
    flags = fault_flags(frame)
    count = flags.sum(axis=1)
    single = flags.argmax(axis=1) + 1
    return np.where(count == 0, 0, np.where(count >= 2, 6, single)).astype(int)


def test_rules():
    # Five raw features, then expected label. Includes threshold boundaries.
    cases = [
        (32, 12.60, 8, 50, 25, 0),
        (32, 11.00, 8, 50, 25, 0),
        (32, 10.99, 8, 50, 25, 1),
        (32, 14.20, 8, 50, 25, 0),
        (32, 14.21, 8, 50, 25, 2),
        (32, 12.60, 14.99, 50, 25, 0),
        (32, 12.60, 15.00, 50, 25, 3),
        (60, 12.60, 8, 50, 40, 4),
        (49.99, 12.60, 8, 50, 25, 0),
        (50, 12.60, 8, 50, 25, 4),
        (32, 12.60, 8, 84.99, 25, 0),
        (32, 12.60, 8, 85.00, 25, 5),
        (54, 12.60, 8, 50, 45.00, 5),
        (66.12, 12.55, 17.77, 90.50, 40.70, 6),
        (50.81, 8.89, 14.45, 79.00, 34.80, 1),
        (65, 12.60, 8, 50, 25, 4),  # two thermal clauses count as one category
        (50, 12.60, 8, 90, 46, 5),  # two environmental clauses count as one
    ]
    tests = pd.DataFrame(cases, columns=FEATURES + ["expected"])
    tests["actual"] = assign_labels(tests)
    tests["class"] = tests["actual"].map(CLASS_NAMES)
    assert tests["expected"].equals(tests["actual"]), "Label-rule test failed"
    print("LABEL RULE TESTS:", len(tests), "/", len(tests), "PASS")
    print(tests.to_string(index=False))
    return tests


# Step 22.5 — AI-assisted sample generation
def candidates(rng, n, mode):
    """Three sampling modes: operating, boundary-focused, sensor-wide."""
    if mode == "wide":
        frame = pd.DataFrame({
            f: rng.uniform(*LIMITS[f], n) for f in FEATURES
        })
    else:
        ta = rng.uniform(10, 55, n)
        tb = ta + rng.uniform(-10, 45, n)
        frame = pd.DataFrame({
            "battery_temp": tb,
            "voltage": rng.uniform(9, 15, n),
            "current": rng.uniform(0, 20, n),
            "humidity": rng.uniform(25, 100, n),
            "ambient_temp": ta,
        })
        if mode == "boundary":
            # Bias one randomly chosen feature toward a decision boundary.
            # Label the resulting complete vector, not the targeted feature.
            target = rng.integers(0, 7, n)
            for k, feature, threshold, radius in [
                (0, "voltage", 11.00, 0.35),
                (1, "voltage", 14.20, 0.35),
                (2, "current", 15.00, 1.00),
                (3, "battery_temp", 60.00, 2.00),
                (5, "humidity", 85.00, 3.00),
                (6, "ambient_temp", 45.00, 2.00),
            ]:
                mask = target == k
                frame.loc[mask, feature] = threshold + rng.uniform(
                    -radius, radius, mask.sum()
                )
            mask = target == 4
            frame.loc[mask, "battery_temp"] = (
                frame.loc[mask, "ambient_temp"]
                + 25.00 + rng.uniform(-2.00, 2.00, mask.sum())
            )
    # Round first; labels must describe the exact precision saved to CSV.
    for f in FEATURES:
        frame[f] = frame[f].clip(*LIMITS[f]).round(2)
        # Avoid a signed zero in the CSV.
        frame[f] = frame[f].where(frame[f] != 0, 0.0)
    frame["label"] = assign_labels(frame)
    return frame


def generate_dataset():
    rng = np.random.default_rng(SEED)
    dataset = pd.DataFrame(columns=FEATURES + ["label"], dtype=float)
    # Per class: 1,200 operating + 500 boundary-focused + 300 sensor-wide.
    # Rejection sampling ensures exact class counts without inventing labels.
    for mode, quota in [("operating", 1200), ("boundary", 500), ("wide", 300)]:
        kept = {label: 0 for label in CLASS_NAMES}
        for _ in range(50):  # bounded loop, fails visibly if targets aren't met
            batch = candidates(rng, 25000, mode)
            # Remove duplicates within candidates and against earlier selections.
            available = pd.concat([dataset, batch], ignore_index=True)
            available = available.drop_duplicates(subset=FEATURES, keep="first")
            available = available.iloc[len(dataset):]
            parts = []
            for label in CLASS_NAMES:
                need = quota - kept[label]
                selected = available.loc[available["label"] == label].head(need)
                kept[label] += len(selected)
                if len(selected):
                    parts.append(selected)
            if parts:
                dataset = pd.concat([dataset, *parts], ignore_index=True)
            if all(count == quota for count in kept.values()):
                break
        if not all(count == quota for count in kept.values()):
            raise RuntimeError(f"Sampling quota not met for {mode}: {kept}")
        print(f"{mode.upper():10s} samples per class: {quota} — PASS")
    # Shuffle class groups before saving.
    dataset["label"] = dataset["label"].astype(int)
    dataset = dataset.iloc[rng.permutation(len(dataset))].reset_index(drop=True)
    return dataset


# Step 22.6 — data quality, label consistency and evidence
def validate_dataset(dataset):
    counts = dataset["label"].value_counts().sort_index().reindex(CLASS_NAMES, fill_value=0)
    assert dataset.shape == (14000, 6)
    assert list(dataset.columns) == FEATURES + ["label"]
    assert np.isfinite(dataset[FEATURES].to_numpy()).all()
    assert dataset.isna().sum().sum() == 0
    assert dataset.duplicated(subset=FEATURES).sum() == 0
    assert (counts == SAMPLES_PER_CLASS).all()
    for f, (lo, hi) in LIMITS.items():
        assert dataset[f].between(lo, hi).all(), f"Out of range: {f}"
    mismatch = int(np.count_nonzero(dataset["label"].to_numpy() != assign_labels(dataset)))
    assert mismatch == 0, "Stored labels differ from rules"

    summary = pd.DataFrame({
        "class_id": list(CLASS_NAMES),
        "class_name": list(CLASS_NAMES.values()),
        "samples": counts.to_numpy(),
        "percent": (100 * counts / len(dataset)).round(2).to_numpy(),
    })
    print("\nDATASET GENERATION AND VALIDATION")
    print("Shape:", dataset.shape)
    print("Total samples:", len(dataset))
    print("Input features:", len(FEATURES))
    print("Classes:", len(CLASS_NAMES))
    print("Missing values:", int(dataset.isna().sum().sum()))
    print("Duplicate feature vectors:", int(dataset.duplicated(subset=FEATURES).sum()))
    print("Out-of-range values: 0")
    print("Label mismatches:", mismatch)
    print("DATASET STATUS: PASS")
    print("\nCLASS DISTRIBUTION")
    print(summary.to_string(index=False))
    print("\nFIRST 10 SAMPLES")
    print(dataset.head(10).to_string(index=False))
    print("\nFEATURE RANGES")
    print(dataset[FEATURES].agg(["min", "max", "mean"]).round(2).to_string())
    return summary


def save_chart(summary):
    fig, ax = plt.subplots(figsize=(11, 5.8))
    bars = ax.barh(summary["class_name"], summary["samples"], color="#167D8D")
    ax.invert_yaxis()
    ax.set_xlim(0, 2400)
    ax.bar_label(bars, labels=[f"{v:,}" for v in summary["samples"]], padding=6)
    ax.set_xlabel("Number of synthetic samples")
    ax.set_title("Sentinel AI — Balanced seven-class dataset\n14,000 total samples")
    ax.spines[["top", "right", "left"]].set_visible(False)
    ax.grid(axis="x", color="#dce5e9", linewidth=.7)
    ax.set_axisbelow(True)
    fig.tight_layout()
    fig.savefig(OUTPUT / "SentinelAI_Class_Distribution.png", dpi=180)
    plt.show()
    plt.close(fig)


if __name__ == "__main__":
    rule_tests = test_rules()
    dataset = generate_dataset()
    summary = validate_dataset(dataset)
    csv_path = OUTPUT / "SentinelAI_Dataset_14000.csv"
    dataset.to_csv(csv_path, index=False, float_format="%.2f", lineterminator="\n")
    # Check the serialized CSV, not just the in-memory DataFrame.
    saved = pd.read_csv(csv_path)
    assert saved.equals(dataset)
    print("\nCSV export and read-back: PASS")
    print("Saved:", csv_path.name)
    save_chart(summary)
