"""Compare the WinPE serial report with the host scan, ignoring EFI console text."""
from pathlib import Path
import csv
import re

base = Path(__file__).resolve().parents[1] / "build/m14"
row = re.compile(r"([\w.-]+\.xvd)\t(\d+)\t([^\t\r\n]+)\t(\d+)", re.I)

def load(path):
    data = path.read_bytes().decode("utf-8", errors="replace")
    entries = row.findall(data)
    by_name = {name: (int(size), status, int(pages)) for name, size, status, pages in entries}
    if len(entries) != 46 or len(by_name) != 46 or "COMPLETE 46/46" not in data:
        raise SystemExit(f"{path.name} has {len(entries)} rows. Expected 46 unique successful checks.")
    return by_name

host = load(base / "host.tsv")
guest = load(base / "scan.tsv")
if guest != host or any(result != "Matched" for size, result, pages in guest.values()):
    raise SystemExit("Host and guest reports disagree or a hash check failed.")
with (base / "results.tsv").open("w", newline="", encoding="utf-8") as f:
    out = csv.writer(f, delimiter="\t")
    out.writerow(["File", "Bytes", "Hash tree", "Data pages", "Publisher signature"])
    for name in sorted(guest, key=str.casefold):
        out.writerow([name, *guest[name], "Unchecked"])
print(len(guest), "matching reports,", sum(v[0] for v in guest.values()), "bytes,",
      sum(v[2] for v in guest.values()), "data pages")
