#!/usr/bin/env bash
# Scan BCnBench release binaries with the VirusTotal API v3.
#
# Usage: scripts/virustotal-scan.sh <dist-dir>
# Env:
#   VIRUSTOTAL_API_KEY  required; without it the scan is skipped (exit 0)
#   VT_API_BASE         API base URL (default https://www.virustotal.com/api/v3)
#   VT_POLL_INTERVAL    seconds between analysis polls (default 30)
#   VT_MAX_POLLS        max analysis polls per file (default 20)
#
# For each binary found in <dist-dir> the script checks whether
# VirusTotal already knows the file by SHA-256, uploads it if not,
# waits for the analysis, and collects last_analysis_stats.
# A Markdown report is written to <dist-dir>/virustotal-report.md and,
# when running under GitHub Actions, appended to the step summary.
# The scan is advisory only: this script always exits 0 so a quota
# error or a detection can never block a release. Files are checked
# in before upload, which keeps the free-tier request budget
# (4 requests/minute, 500/day) for genuinely new hashes.

set -u

DIST="${1:?dist dir required}"
API_BASE="${VT_API_BASE:-https://www.virustotal.com/api/v3}"
POLL_INTERVAL="${VT_POLL_INTERVAL:-30}"
MAX_POLLS="${VT_MAX_POLLS:-20}"
REPORT="$DIST/virustotal-report.md"

if [ -z "${VIRUSTOTAL_API_KEY:-}" ]; then
  echo "::warning::VIRUSTOTAL_API_KEY is not set, skipping VirusTotal scan"
  exit 0
fi

# shellcheck disable=SC2329  # called through function table below
vt_get() { # url outfile -> http code
  curl -s -o "$2" -w '%{http_code}' -H "x-apikey: $VIRUSTOTAL_API_KEY" "$1"
}

stats_row() { # response.json sha label -> markdown row (or error row)
  local resp="$1" sha="$2" label="$3" mal sus und engines
  mal=$(jq -r '.data.attributes.last_analysis_stats.malicious // "?"' "$resp")
  sus=$(jq -r '.data.attributes.last_analysis_stats.suspicious // "?"' "$resp")
  und=$(jq -r '.data.attributes.last_analysis_stats.undetected // "?"' "$resp")
  engines=$(jq -r '[.data.attributes.last_analysis_results
      | to_entries[]
      | select(.value.category == "malicious" or .value.category == "suspicious")
      | "\(.key) (\(.value.category))"] | join(", ")' "$resp")
  [ -z "$engines" ] && engines="-"
  echo "| $label | $mal | $sus | $und | $engines | [report](https://www.virustotal.com/gui/file/$sha) |"
}

{
  echo "## VirusTotal scan"
  echo
  echo "Scanned with the VirusTotal API (v3) after the build. Undetected engines mean no detection at scan time, not a safety guarantee. Unsigned fresh builds can occasionally be flagged by a heuristics engine; check the linked report before downloading."
  echo
  echo "| File | Malicious | Suspicious | Undetected | Flagged by | Link |"
  echo "|---|---|---|---|---|---|"
} > "$REPORT"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

for name in BCnBench_x64.exe BCnBench_x32.exe BCnBench_linux_x64; do
  file="$DIST/$name"
  [ -f "$file" ] || continue
  sha="$(sha256sum "$file" | cut -d' ' -f1)"
  echo "Scanning $name ($sha)"

  code="$(vt_get "$API_BASE/files/$sha" "$work/file.json")"
  if [ "$code" = "404" ]; then
    code="$(curl -s -o "$work/upload.json" -w '%{http_code}' \
      -X POST -H "x-apikey: $VIRUSTOTAL_API_KEY" -F "file=@$file" "$API_BASE/files")"
    if [ "$code" != "200" ]; then
      echo "| $name | upload failed (HTTP $code) | | | | |" >> "$REPORT"
      continue
    fi
    analysis_id="$(jq -r '.data.id // empty' "$work/upload.json")"
    status="queued"
    tries=0
    while [ "$status" != "completed" ] && [ "$tries" -lt "$MAX_POLLS" ]; do
      sleep "$POLL_INTERVAL"
      vt_get "$API_BASE/analyses/$analysis_id" "$work/analysis.json" >/dev/null
      status="$(jq -r '.data.attributes.status // "unknown"' "$work/analysis.json")"
      tries=$((tries + 1))
    done
    code="$(vt_get "$API_BASE/files/$sha" "$work/file.json")"
  fi

  case "$code" in
    200) stats_row "$work/file.json" "$sha" "$name" >> "$REPORT" ;;
    429) echo "| $name | rate limited by VirusTotal, scan skipped | | | | |" >> "$REPORT" ;;
    *)   echo "| $name | lookup failed (HTTP $code) | | | | |" >> "$REPORT" ;;
  esac
  sleep 2
done

cat "$REPORT"
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  cat "$REPORT" >> "$GITHUB_STEP_SUMMARY"
fi
exit 0
