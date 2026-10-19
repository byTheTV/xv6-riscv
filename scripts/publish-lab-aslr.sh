#!/usr/bin/env bash
# Публикация лабы ASLR по process.md: чистый main + ветка lab-aslr + PR.
set -euo pipefail
cd "$(dirname "$0")/.."

GH="${GH:-gh}"
if ! command -v "$GH" >/dev/null 2>&1 && test -x "$HOME/.local/bin/gh"; then
  GH="$HOME/.local/bin/gh"
fi

if ! "$GH" auth status -h github.com >/dev/null 2>&1; then
  echo "Нужен вход в GitHub (один раз):"
  "$GH" auth login -h github.com -p https -w
fi

"$GH" auth setup-git

git fetch origin

if ! git show-ref --verify --quiet refs/heads/main; then
  echo "Нет локальной ветки main" >&2
  exit 1
fi
if ! git show-ref --verify --quiet refs/heads/lab-aslr; then
  echo "Нет локальной ветки lab-aslr" >&2
  exit 1
fi

echo "→ origin/main = Initial commit (откат удалённого main)"
git remote set-url origin git@github.com:byTheTV/xv6-riscv.git
git push origin main --force-with-lease

echo "→ origin/lab-aslr"
git push -u origin lab-aslr

if "$GH" pr list --head lab-aslr --base main --json number --jq '.[0].number' 2>/dev/null | grep -q .; then
  echo "PR lab-aslr → main уже есть:"
  "$GH" pr list --head lab-aslr --base main
  exit 0
fi

BODY_FILE="$(mktemp)"
cat >"$BODY_FILE" <<'EOF'
Преподаватель: <TODO: ФИО>.

## Описание изменений

Лабораторная ASLR для xv6-riscv:

- рандомизация load bias и stack gap при `exec`;
- runtime-переключатель `/rvspace`;
- релокация указателей в `.data`, `heapbase` для lazy sbrk;
- `aslrtest`, демо `victim`/`payload`, заметки в `notes/`.

Тесты: `python3 test-xv6.py -q usertests` — ALL TESTS PASSED (Docker).
EOF

"$GH" pr create --base main --head lab-aslr \
  --title "ЛР(aslr) <TODO: группа> <TODO: Фамилия> <TODO: Имя>" \
  --body-file "$BODY_FILE"
rm -f "$BODY_FILE"
