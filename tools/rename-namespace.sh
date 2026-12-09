#!/usr/bin/env bash
# Renames HEngine::* engine sources into HLIB::Engine::* inside a target directory.
# Preserves HSL, hslc, hz script API, and HLOG_* macros per HLIB-Plan.md section 4.
set -euo pipefail

if [ "$#" -lt 1 ]; then
  echo "Usage: $0 <directory>" >&2
  exit 1
fi

TARGET_DIR="$1"
if [ ! -d "$TARGET_DIR" ]; then
  echo "ERROR: directory not found: $TARGET_DIR" >&2
  exit 1
fi

# 1. Move include/HEngine -> include/HLIB/Engine
while IFS= read -r dir; do
  parent="$(dirname "$dir")"
  mkdir -p "$parent/HLIB"
  mv "$dir" "$parent/HLIB/Engine"
done < <(find "$TARGET_DIR" -type d -path "*/include/HEngine" | sort)

# 2. Rewrite namespaces, includes, CMake targets and options in source/header/CMake files
python3 - "$TARGET_DIR" <<'PYEOF'
import os, re, sys

root = sys.argv[1]
exts = {'.h', '.hpp', '.c', '.cpp', '.cc', '.inc', '.txt', '.cmake'}

replacements = [
    # Include paths
    (r'(["<])HEngine/', r'\1HLIB/Engine/'),
    # C++ namespace declarations & qualifiers
    (r'\bnamespace[ \t]+HEngine\b', 'namespace HLIB::Engine'),
    (r'\bHEngine::', 'HLIB::Engine::'),
    # CMake targets
    (r'\bHEngineCore\b', 'HLIBEngineCore'),
    (r'\bHEngineShaders\b', 'HLIBEngineShaders'),
    (r'\bHEngineScene\b', 'HLIBEngineScene'),
    (r'\bHEngineRHI\b', 'HLIBEngineRHI'),
    (r'\bHEngineAPI\b', 'HLIBEngineAPI'),
    # CMake options & shader dir macro
    (r'\bHENGINE_VULKAN\b', 'HLIB_ENGINE_VULKAN'),
    (r'\bHENGINE_GLES\b', 'HLIB_ENGINE_GLES'),
    (r'\bHENGINE_SDL\b', 'HLIB_ENGINE_SDL'),
    (r'\bHENGINE_SHADER_DIR_DEFAULT\b', 'HLIB_ENGINE_SHADER_DIR_DEFAULT'),
    (r'\bHENGINE_SHADER_DIR\b', 'HLIB_ENGINE_SHADER_DIR'),
]

compiled = [(re.compile(p), r) for p, r in replacements]
changed = 0

for dirpath, _, filenames in os.walk(root):
    for fn in filenames:
        _, ext = os.path.splitext(fn)
        if ext not in exts and fn != 'CMakeLists.txt':
            continue
        path = os.path.join(dirpath, fn)
        with open(path, 'r', encoding='utf-8', errors='surrogateescape') as f:
            orig = f.read()
        text = orig
        for pat, rep in compiled:
            text = pat.sub(rep, text)
        if text != orig:
            with open(path, 'w', encoding='utf-8', errors='surrogateescape') as f:
                f.write(text)
            changed += 1

print(f"rename-namespace.sh: updated {changed} files under {root}")
PYEOF
