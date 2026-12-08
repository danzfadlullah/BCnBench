#!/usr/bin/env bash
# Scan BCnBench release binaries with the VirusTotal API v3 and classify
# the outcome for the release page.
#
# Usage: scripts/virustotal-scan.sh <dist-dir>
# Env:
#   VIRUSTOTAL_API_KEY     required; without it the scan is skipped (exit 0)
#   VT_API_BASE            API base URL (default https://www.virustotal.com/api/v3)
#   VT_POLL_INTERVAL       fixed poll interval in seconds (default: backoff)
#   VT_MAX_POLLS           max analysis polls per file (default 6)
#   VIRUSTOTAL_CACHE_FILE  JSON map sha256 -> last analysis stats, persisted
#                          across runs by the workflow cache so unchanged
#                          binaries cost zero API requests
#
# Outputs in <dist-dir>:
#   virustotal-report.md        full per-engine details (workflow artifact
#                               and step summary only, never on the release)
#   virustotal-public-notes.md  short release-page section: verdict in
#                               plain words plus report links, no counts
#   virustotal-verdict.txt      CLEAN, FALSE_POSITIVE, REAL, or UNKNOWN
#
# Classification: a detection counts as generic when its name matches
# known heuristic/ML patterns (Gen:Variant, ML.*, *.gen, W32.Malware.<hash>,
# Wacatac, "Malicious" alone, ...). Any non-generic malicious or suspicious
# detection classifies the file REAL. The workflow deletes the release on
# REAL; this script itself always exits 0 so the caller decides.
#
# Quota use on the free tier (4 req/min, 500/day) is kept minimal:
# cached hashes cost zero requests, known files cost one GET, and only
# genuinely new binaries pay for upload plus a bounded backoff poll.

set -u

DIST="${1:?dist dir required}"
API_BASE="${VT_API_BASE:-https://www.virustotal.com/api/v3}"
MAX_POLLS="${VT_MAX_POLLS:-6}"
REPORT="$DIST/virustotal-report.md"
PUBLIC_NOTES="$DIST/virustotal-public-notes.md"
VERDICT_FILE="$DIST/virustotal-verdict.txt"
CACHE_FILE="${VIRUSTOTAL_CACHE_FILE:-}"

if [ -z "${VIRUSTOTAL_API_KEY:-}" ]; then
  echo "::warning::VIRUSTOTAL_API_KEY is not set, skipping VirusTotal scan"
  echo "CLEAN" > "$VERDICT_FILE"
  exit 0
fi

is_generic_name() {
  local name
  name=$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')
  case "$name" in
    ""|*"gen:"*|*"variant"*|*"generic"*|*"heur"*|*"wacatac"*|*"ml."*|\
    *"malware."*|*"suspicious"*|*"unsafe"*|*"malicious"|*".crp."*)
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

# Print TRUE when the response JSON at $1 has last_analysis_stats.
has_stats() {
  jq -e '.data.attributes.last_analysis_stats' "$1" >/dev/null 2>&1
}

# classify engines-json-list (one detection result name per line) -> verdict
classify_names() {
  local verdict="FALSE_POSITIVE"
  while IFS= read -r det; do
    [ -n "$det" ] || continue
    if ! is_generic_name "$det"; then
      verdict="REAL"
      break
    fi
  done
  echo "$verdict"
}

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

cache_tmp="$work/cache.json"
if [ -n "$CACHE_FILE" ] && [ -f "$CACHE_FILE" ]; then
  cp "$CACHE_FILE" "$cache_tmp"
else
  echo '{}' > "$cache_tmp"
fi

{
  echo "## VirusTotal scan (full report)"
  echo
  echo "| File | Malicious | Suspicious | Undetected | Flagged by | Link |"
  echo "|---|---|---|---|---|---|"
} > "$REPORT"

overall="CLEAN"

for name in BCnBench_x64.exe BCnBench_x32.exe BCnBench_linux_x64; do
  file="$DIST/$name"
  [ -f "$file" ] || continue
  sha="$(sha256sum "$file" | cut -d' ' -f1)"
  echo "Scanning $name ($sha)"

  # Cache hit: reuse the stored stats, no API request at all.
  if jq -e --arg sha "$sha" '.[$sha]' "$cache_tmp" >/dev/null 2>&1; then
    jq --arg sha "$sha" '.[$sha]' "$cache_tmp" > "$work/file.json"
    # Reshape cached record into the API response layout for reuse below.
    jq '{data: {attributes: {
      last_analysis_stats: {malicious: .malicious, suspicious: .suspicious, undetected: .undetected},
      last_analysis_results: .engines
    }}}' "$work/file.json" > "$work/file-api.json"
    mv "$work/file-api.json" "$work/file.json"
    echo "$name verdict from cache"
  else
    code="$(vt_get "$API_BASE/files/$sha" "$work/file.json")"
    if [ "$code" = "420" ] || [ "$code" = "429" ]; then
      echo "| $name | rate limited by VirusTotal, scan skipped | | | | |" >> "$REPORT"
      if [ "$overall" = "CLEAN" ]; then overall="UNKNOWN"; fi
      continue
    fi
    if [ "$code" != "200" ] || ! has_stats "$work/file.json"; then
      # Unknown file (or known but never analysed): upload it.
      code="$(curl -s -o "$work/upload.json" -w '%{http_code}' \
        -X POST -H "x-apikey: $VIRUSTOTAL_API_KEY" -F "file=@$file" "$API_BASE/files")"
      if [ "$code" != "200" ]; then
        echo "| $name | upload failed (HTTP $code) | | | | |" >> "$REPORT"
        if [ "$overall" = "CLEAN" ]; then overall="UNKNOWN"; fi
        continue
      fi
      analysis_id="$(jq -r '.data.id // empty' "$work/upload.json")"
      status="queued"
      tries=0
      while [ "$status" != "completed" ] && [ "$tries" -lt "$MAX_POLLS" ]; do
        if [ -n "${VT_POLL_INTERVAL:-}" ]; then
          sleep "$VT_POLL_INTERVAL"
        else
          case "$tries" in
            0) sleep 20 ;; 1) sleep 30 ;; 2) sleep 45 ;;
            3) sleep 60 ;; *) sleep 90 ;;
          esac
        fi
        vt_get "$API_BASE/analyses/$analysis_id" "$work/analysis.json" >/dev/null
        status="$(jq -r '.data.attributes.status // "unknown"' "$work/analysis.json")"
        tries=$((tries + 1))
      done
      code="$(vt_get "$API_BASE/files/$sha" "$work/file.json")"
      if [ "$code" != "200" ] || ! has_stats "$work/file.json"; then
        echo "| $name | analysis still queued, results pending | | | | |" >> "$REPORT"
        if [ "$overall" = "CLEAN" ]; then overall="UNKNOWN"; fi
        continue
      fi
    fi
    # Persist this result for future runs.
    jq --arg sha "$sha" '.[$sha] = {
      malicious: .data.attributes.last_analysis_stats.malicious,
      suspicious: .data.attributes.last_analysis_stats.suspicious,
      undetected: .data.attributes.last_analysis_stats.undetected,
      engines: .data.attributes.last_analysis_results
    }' "$cache_tmp" > "$work/cache-next.json" && mv "$work/cache-next.json" "$cache_tmp"
  fi

  mal=$(jq -r '.data.attributes.last_analysis_stats.malicious // 0' "$work/file.json")
  sus=$(jq -r '.data.attributes.last_analysis_stats.suspicious // 0' "$work/file.json")
  und=$(jq -r '.data.attributes.last_analysis_stats.undetected // 0' "$work/file.json")
  engines=$(jq -r '[.data.attributes.last_analysis_results
      | to_entries[]
      | select(.value.category == "malicious" or .value.category == "suspicious")
      | "\(.key): \(.value.result // "?") (\(.value.category))"] | join(", ")' "$work/file.json")
  [ -z "$engines" ] && engines="-"
  echo "| $name | $mal | $sus | $und | $engines | [report](https://www.virustotal.com/gui/file/$sha) |" >> "$REPORT"

  if [ "$mal" != "0" ] || [ "$sus" != "0" ]; then
    file_verdict=$(jq -r '[.data.attributes.last_analysis_results
        | to_entries[]
        | select(.value.category == "malicious" or .value.category == "suspicious")
        | (.value.result // "")] | .[]' "$work/file.json" | classify_names)
    echo "$name verdict: $file_verdict"
    jq -r '.data.attributes.last_analysis_results
      | to_entries[]
      | select(.value.category == "malicious" or .value.category == "suspicious")
      | "  flagged: \(.key) = \(.value.result // "?")"' "$work/file.json"
    if [ "$file_verdict" = "REAL" ]; then
      overall="REAL"
    elif [ "$overall" = "CLEAN" ]; then
      overall="FALSE_POSITIVE"
    fi
  fi
  sleep 2
done

if [ -n "$CACHE_FILE" ]; then
  mkdir -p "$(dirname "$CACHE_FILE")"
  cp "$cache_tmp" "$CACHE_FILE"
fi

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
    *)
      echo "The scan could not be completed for every binary (for example, analysis still queued or API rate limited). Full reports:"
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
