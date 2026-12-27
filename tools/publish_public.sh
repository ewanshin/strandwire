#!/bin/bash
# Build the branch that goes to the public repository: the commits of `work` with their English
# commit messages and without CLAUDE.md, wirecore/CLAUDE.md and tools/private_names.txt. The private
# repository keeps Korean messages; the English text of each commit is a git note under refs/notes/en
# (git notes --ref=en add -m "..." <commit>). A commit without a note stops the script. The three files
# are private (working rules and the list of private names), so they are removed from every commit.
# A new public commit whose message matches a pattern of tools/private_names.txt also stops the script.
# An invalid pattern in that file stops the script before anything is rewritten.
# Run from the repository root in git bash. Then check that public/master is an ancestor of public-en, and
#   git push public public-en:master
#
# 공개 저장소에 올릴 브랜치를 만든다: `work`의 커밋에 영어 커밋 메시지를 붙이고 CLAUDE.md,
# wirecore/CLAUDE.md, tools/private_names.txt를 뺀 것. 사설 저장소는 한국어 메시지를 유지하고, 각 커밋의
# 영어 메시지는 refs/notes/en 아래의 git note다(git notes --ref=en add -m "..." <commit>). 노트가 없는
# 커밋이 있으면 멈춘다. 세 파일은 사설 자료(작업 규칙과 비공개 이름 목록)라 모든 커밋에서 제거한다.
# 새로 공개하는 커밋의 메시지가 tools/private_names.txt의 패턴에 걸려도 멈춘다.
# 그 파일에 잘못된 패턴이 있으면 아무것도 다시 쓰기 전에 멈춘다.
# 저장소 루트에서 git bash로 실행한다. 그다음 public/master가 public-en의 조상인지 확인하고
#   git push public public-en:master
set -e

# The patterns live in their own file because this script is published.
#
# 이 스크립트는 공개되므로 패턴은 별도 파일에 둔다.
names=tools/private_names.txt
if [ ! -f "$names" ]; then
    echo "$names is missing: cannot check the public commit messages"
    exit 1
fi
# Drop comments and blank lines. An empty pattern list would let everything pass.
#
# 주석과 빈 줄은 버린다. 패턴 목록이 비면 모든 메시지가 통과한다.
patterns=$(tr -d '\r' < "$names" | grep -vE '^[[:space:]]*(#|$)' || true)
if [ -z "$patterns" ]; then
    echo "$names has no patterns"
    exit 1
fi
# grep exits 2 on a pattern it cannot compile. Check each pattern on its own, so that the script names
# the bad one and stops before anything is rewritten.
#
# grep은 컴파일할 수 없는 패턴에 2로 끝난다. 패턴을 하나씩 검사해 잘못된 패턴을 알려 주고, 아무것도 다시
# 쓰기 전에 멈춘다.
while IFS= read -r p; do
    status=0
    grep -E -e "$p" < /dev/null || status=$?
    if [ "$status" -ge 2 ]; then
        echo "$names has an invalid pattern: $p"
        exit 1
    fi
done <<< "$patterns"

missing=$(git rev-list work | while read c; do git notes --ref=en show "$c" > /dev/null 2>&1 || echo "$c"; done)
if [ -n "$missing" ]; then
    echo "commits without an English note (refs/notes/en):"
    echo "$missing" | while read c; do git log -1 --format='  %h %s' "$c"; done
    exit 1
fi

git branch -f public-en work
FILTER_BRANCH_SQUELCH_WARNING=1 git filter-branch -f \
    --msg-filter 'git notes --ref=en show "$GIT_COMMIT" 2>/dev/null || cat' \
    --index-filter 'git rm -q --cached --ignore-unmatch CLAUDE.md wirecore/CLAUDE.md tools/private_names.txt' \
    public-en > /dev/null
if git ls-tree -r --name-only public-en | grep -qxE '(wirecore/)?CLAUDE\.md|tools/private_names\.txt'; then
    echo "CLAUDE.md, wirecore/CLAUDE.md or tools/private_names.txt is still in public-en"
    exit 1
fi

# A commit that only touches a removed file stays as an empty commit and keeps its message, so the
# messages are checked. Commits already on public/master are public; without that ref, check them all.
#
# 제거되는 파일만 바꾼 커밋은 빈 커밋으로 남고 메시지가 유지된다. 그래서 메시지를 검사한다.
# public/master에 있는 커밋은 이미 공개됐다. 그 ref가 없으면 전부 검사한다.
range=public-en
if git rev-parse -q --verify public/master > /dev/null; then
    range=public/master..public-en
fi
leaked=0
for c in $(git rev-list "$range"); do
    # grep exits 1 on no match and 2 or more on a failure. A failure must not count as no match, so
    # nothing follows grep in the pipe: its status is the status of the assignment.
    #
    # grep은 일치가 없으면 1, 실패하면 2 이상으로 끝난다. 실패를 일치 없음으로 치면 안 되므로 파이프에서 grep
    # 뒤에 아무것도 두지 않는다. grep의 상태가 대입문의 상태가 된다.
    status=0
    word=$(git log -1 --format=%B "$c" | grep -i -o -E -f <(printf '%s\n' "$patterns")) || status=$?
    if [ "$status" -ge 2 ]; then
        echo "grep failed on the message of $c"
        exit 1
    fi
    word=${word%%$'\n'*}
    if [ -n "$word" ]; then
        git log -1 --format='private name in the message of %h %s' "$c"
        echo "  matched: $word"
        leaked=1
    fi
done
if [ "$leaked" -ne 0 ]; then
    echo "do not push public-en: fix the English notes and run this script again"
    exit 1
fi
echo "public-en is ready (English messages, no CLAUDE.md, no wirecore/CLAUDE.md, no tools/private_names.txt):"
git log --oneline -3 public-en
