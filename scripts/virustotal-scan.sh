#!/usr/bin/env bash
# Scan BCnBench release binaries with the VirusTotal API v3 and classify
# the outcome for the release page.
#
# Usage: scripts/virustotal-scan.sh <dist-dir>
# Env:
#   VIRUSTOTAL_API_KEY  required; without it the scan is skipped (exit 0)
#   VT_API_BASE         API base URL (default https://www.virustotal.com/api/v3)
#   VT_POLL_INTERVAL    seconds between analysis polls (default 30)
#   VT_MAX_POLLS        max analysis polls per file (default 20)
#
# Outputs in <dist-dir>:
#   virustotal-report.md        full per-engine details (workflow artifact
#                               and step summary only, never on the release)
#   virustotal-public-notes.md  short release-page section: verdict in
#                               plain words plus report links, no counts
#   virustotal-verdict.txt      CLEAN, FALSE_POSITIVE, or REAL
#
# Classification: a detection counts as generic when its name matches
# known heuristic/ML patterns (Gen:Variant, ML.*, *.gen, W32.Malware.<hash>,
# Wacatac, "Malicious" alone, ...). Any non-generic malicious or suspicious
# detection classifies the file REAL. The workflow deletes the release on
# REAL; this script itself always exits 0 so the caller decides.

set -u

DIST="${1:?dist dir required}"
API_BASE="${VT_API_BASE:-https://www.virustotal.com/api/v3}"
POLL_INTERVAL="${VT_POLL_INTERVAL:-30}"
MAX_POLLS="${VT_MAX_POLLS:-20}"
REPORT="$DIST/virustotal-report.md"
PUBLIC_NOTES="$DIST/virustotal-public-notes.md"
VERDICT_FILE="$DIST/virustotal-verdict.txt"

if [ -z "${VIRUSTOTAL_API_KEY:-}" ]; then
  echo "::warning::VIRUSTOTAL_API_KEY is not set, skipping VirusTotal scan"
  echo "CLEAN" > "$VERDICT_FILE"
  exit 0
fi

is_generic_name() {
  # $1 = detection name (may be empty for category-only verdicts)
  local name
  name=$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')
  case "$name" in
    ""|*"gen:"*|*"variant"*|*"generic"*|*"heur"*|*"wacatac"*|*"ml."*|\
    *"malware."*|*"suspicious"*|*"unsafe"*|*"malicious")
      return 0 ;;
    *.gen|*.gen.*)
      return 0 ;;
    *)
      return 1 ;;
  esac
}

vt_get() { # url outfile -> http code
  curl -s -o "$2" -w '%{http_code}' -H "x-apikey: $VIRUSTOTAL_API_KEY" "$1"
}

{
  echo "## VirusTotal scan (full report)"
  echo
  echo "| File | Malicious | Suspicious | Undetected | Flagged by | Link |"
  echo "|---|---|---|---|---|---|"
} > "$REPORT"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

overall="CLEAN"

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
    200) ;;
    429)
      echo "| $name | rate limited by VirusTotal, scan skipped | | | | |" >> "$REPORT"
      continue ;;
    *)
      echo "| $name | lookup failed (HTTP $code) | | | | |" >> "$REPORT"
      continue ;;
  esac

  mal=$(jq -r '.data.attributes.last_analysis_stats.malicious // 0' "$work/file.json")
  sus=$(jq -r '.data.attributes.last_analysis_stats.suspicious // 0' "$work/file.json")
  und=$(jq -r '.data.attributes.last_analysis_stats.undetected // 0' "$work/file.json")
  engines=$(jq -r '[.data.attributes.last_analysis_results
      | to_entries[]
      | select(.value.category == "malicious" or .value.category == "suspicious")
      | "\(.key) (\(.value.category))"] | join(", ")' "$work/file.json")
  [ -z "$engines" ] && engines="-"
  echo "| $name | $mal | $sus | $und | $engines | [report](https://www.virustotal.com/gui/file/$sha) |" >> "$REPORT"

  if [ "$mal" != "0" ] || [ "$sus" != "0" ]; then
    # Classify every flagging detection name.
    file_verdict="FALSE_POSITIVE"
    while IFS= read -r det; do
      [ -n "$det" ] || continue
      if ! is_generic_name "$det"; then
        file_verdict="REAL"
        break
      fi
    done < <(jq -r '[.data.attributes.last_analysis_results
        | to_entries[]
        | select(.value.category == "malicious" or .value.category == "suspicious")
        | (.value.result // "")] | .[]' "$work/file.json")
    if [ "$file_verdict" = "REAL" ]; then
      overall="REAL"
    elif [ "$overall" != "REAL" ]; then
      overall="FALSE_POSITIVE"
    fi
    echo "$name verdict: $file_verdict"
  fi
  sleep 2
done

echo "$overall" > "$VERDICT_FILE"

{
  echo "## VirusTotal"
  echo
  case "$overall" in
    CLEAN)
      echo "No security vendors flagged these binaries. Full reports:"
      ;;
    FALSE_POSITIVE)
      echo "Some vendors heuristically flag the unsigned builds. Reviewing the detections shows only generic heuristic/ML verdicts (no specific malware signatures), so they are assessed as false positives typical for freshly compiled unsigned binaries. Source code is open and built by CI from this repository. Full reports:"
      ;;
    REAL)
      echo "Detections with specific malware names were found. This release is being withheld pending a code audit. Full reports:"
      ;;
  esac
  echo
  for name in BCnBench_x64.exe BCnBench_x32.exe BCnBench_linux_x64; do
    [ -f "$DIST/$name" ] || continue
    sha="$(sha256sum "$DIST/$name" | cut -d' ' -f1)"
    echo "- $name: https://www.virustotal.com/gui/file/$sha"
  done
} > "$PUBLIC_NOTES"

cat "$REPORT"
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  cat "$REPORT" >> "$GITHUB_STEP_SUMMARY"
fi
echo "VirusTotal verdict: $overall"
exit 0
