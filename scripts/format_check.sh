#!/bin/bash
# Format checker for Cosmo C++ source files.
# Uses clang-format with the project's .clang-format configuration.
#
# Usage:
#   scripts/format_check.sh --check          # Check all src/test files, list non-compliant ones
#   scripts/format_check.sh --fix            # Auto-fix all non-compliant files
#   scripts/format_check.sh --diff           # Show detailed diff for each non-compliant file
#   scripts/format_check.sh --staged --check # Check only git-staged files
#   scripts/format_check.sh --staged --fix   # Fix only git-staged files
#   scripts/format_check.sh --base-ref REF --check # Check changes from REF to HEAD

set -euo pipefail

# ── Colors ──────────────────────────────────────────────────────────
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[0;33m'
CYAN='\033[0;36m'
BOLD='\033[1m'
NC='\033[0m'  # No Color

# ── Defaults ────────────────────────────────────────────────────────
MODE=""
STAGED_ONLY=false
BASE_REF=""
PROJECT_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLANG_FORMAT="${CLANG_FORMAT:-clang-format}"
REQUIRED_CLANG_FORMAT_MAJOR=18

# ── Parse arguments ─────────────────────────────────────────────────
usage() {
    echo "Usage: $0 [--staged|--base-ref REF] <--check|--fix|--diff>"
    echo ""
    echo "Options:"
    echo "  --check    Check files, list non-compliant ones (exit code 1 if any found)"
    echo "  --fix      Auto-format all non-compliant files in place"
    echo "  --diff     Show detailed diff for each non-compliant file"
    echo "  --staged   Only process git-staged .h/.cc files"
    echo "  --base-ref REF  Only process .h/.cc files changed between REF and HEAD"
    echo "  -h|--help  Show this help"
    exit 1
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --check)  MODE="check";  shift ;;
        --fix)    MODE="fix";    shift ;;
        --diff)   MODE="diff";   shift ;;
        --staged) STAGED_ONLY=true; shift ;;
        --base-ref)
            [[ -n "${2:-}" ]] || usage
            BASE_REF="$2"
            shift 2 ;;
        -h|--help) usage ;;
        *)
            echo -e "${RED}Error: Unknown option '$1'${NC}"
            usage
            ;;
    esac
done

if [[ -z "$MODE" || ( "$STAGED_ONLY" == true && -n "$BASE_REF" ) ]]; then
    usage
fi

# ── Collect files ───────────────────────────────────────────────────
collect_files() (
    cd "$PROJECT_ROOT"
    if [[ "$STAGED_ONLY" == true || -n "$BASE_REF" ]]; then
        range=(--cached)
        if [[ -n "$BASE_REF" ]]; then
            base=$(git rev-parse --verify --end-of-options "${BASE_REF}^{commit}")
            range=("$base" HEAD)
        fi
        git diff "${range[@]}" --name-only --no-renames --diff-filter=AM -z -- '*.h' '*.cc'
    else
        find src test \
            -type f \( -name '*.h' -o -name '*.cc' \) \
            ! -path '*/build/*' -print0 | sort -z
    fi
)

# A failed Git query must not look like an empty selection.
file_list=$(mktemp)
trap 'rm -f "$file_list"' EXIT
collect_files > "$file_list"
FILES=()
while IFS= read -r -d '' path; do
    case "/$path/" in */3rd/*|*/prebuild/*|*/node_modules/*) continue ;; esac
    FILES+=("$PROJECT_ROOT/$path")
done < "$file_list"

TOTAL=${#FILES[@]}

if [[ $TOTAL -eq 0 ]]; then
    echo -e "${YELLOW}No files to check.${NC}"
    exit 0
fi

# ── Verify clang-format is available ────────────────────────────────
if ! command -v "$CLANG_FORMAT" &> /dev/null; then
    echo -e "${RED}Error: clang-format not found. Install it or set CLANG_FORMAT env var.${NC}"
    exit 1
fi

VERSION=$("$CLANG_FORMAT" --version 2>&1)
echo -e "${CYAN}Using: ${VERSION}${NC}"

if [[ ! "$VERSION" =~ version[[:space:]]+([0-9]+)([.]|$) ]]; then
    echo -e "${RED}Error: unable to determine the clang-format major version.${NC}"
    exit 1
fi

CLANG_FORMAT_MAJOR="${BASH_REMATCH[1]}"
if [[ "$CLANG_FORMAT_MAJOR" -ne "$REQUIRED_CLANG_FORMAT_MAJOR" ]]; then
    echo -e "${RED}Error: clang-format ${REQUIRED_CLANG_FORMAT_MAJOR} is required; found major version ${CLANG_FORMAT_MAJOR}.${NC}"
    echo -e "${CYAN}Install clang-format-${REQUIRED_CLANG_FORMAT_MAJOR} or set CLANG_FORMAT=clang-format-${REQUIRED_CLANG_FORMAT_MAJOR}.${NC}"
    exit 1
fi

echo -e "${CYAN}Scanning ${BOLD}${TOTAL}${NC}${CYAN} files...${NC}"
echo ""

# ── Process files ───────────────────────────────────────────────────
NON_COMPLIANT=()
FIXED=()

for filepath in "${FILES[@]}"; do
    relpath="${filepath#$PROJECT_ROOT/}"

    if [[ "$MODE" == check ]]; then
        "$CLANG_FORMAT" --dry-run --Werror -- "$filepath" || NON_COMPLIANT+=("$relpath")
        continue
    fi
    "$CLANG_FORMAT" "$filepath" > "$file_list"
    if ! diff "$file_list" "$filepath" > /dev/null; then
        case "$MODE" in
            diff)
                NON_COMPLIANT+=("$relpath")
                echo -e "${YELLOW}── ${relpath} ──${NC}"
                diff "$file_list" "$filepath" || true
                echo ""
                ;;
            fix)
                "$CLANG_FORMAT" -i "$filepath"
                FIXED+=("$relpath")
                ;;
        esac
    fi
done

# ── Report ──────────────────────────────────────────────────────────
echo ""
echo -e "${BOLD}═══════════════════════════════════════════════${NC}"

case "$MODE" in
    check|diff)
        COUNT=${#NON_COMPLIANT[@]}
        if [[ $COUNT -eq 0 ]]; then
            echo -e "${GREEN}✅ All ${TOTAL} files are properly formatted.${NC}"
            exit 0
        else
            echo -e "${RED}❌ ${COUNT} / ${TOTAL} files need formatting:${NC}"
            echo ""
            for f in "${NON_COMPLIANT[@]}"; do
                echo -e "  ${YELLOW}•${NC} $f"
            done
            echo ""
            echo -e "${CYAN}Run '${BOLD}scripts/format_check.sh --fix${NC}${CYAN}' to auto-fix.${NC}"
            exit 1
        fi
        ;;
    fix)
        COUNT=${#FIXED[@]}
        if [[ $COUNT -eq 0 ]]; then
            echo -e "${GREEN}✅ All ${TOTAL} files were already properly formatted.${NC}"
        else
            echo -e "${GREEN}✅ Fixed ${COUNT} / ${TOTAL} files:${NC}"
            echo ""
            for f in "${FIXED[@]}"; do
                echo -e "  ${GREEN}✓${NC} $f"
            done
        fi
        exit 0
        ;;
esac
