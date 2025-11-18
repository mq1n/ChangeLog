# ChangeLog

A clean, visual Git diff viewer and patch manager built with C++ and ImGui.

![ChangeLog Preview](assets/preview.png)

## What it does

ChangeLog makes reviewing and applying code changes easier with a friendly GUI. View diffs from Git repos, patch files, or your clipboard in unified or side-by-side mode. Apply entire patches, specific files, or individual hunks with a click.

## Features

- **Visual diff browsing** - Tree view of changed files with color-coded additions/deletions
- **Flexible viewing** - Switch between unified and side-by-side diff views
- **Commit history** - Browse and compare commits from your Git repository
- **Selective patching** - Apply entire patches, single files, or specific hunks
- **Search & navigation** - Find text in diffs (Ctrl+F) and jump to lines (Ctrl+G)
- **Drag & drop** - Drop a folder or patch file to load it instantly
- **Customizable** - Dark/light themes and adjustable colors

## Quick Start

### Build

```bash
mkdir build && cd build
cmake ..
cmake --build .
```

### Run

```bash
./ChangeLog
```

The app opens your current directory. You can:
- Drag & drop a Git repo or .diff/.patch file
- Use File → Open Repo/Patch File
- Paste a diff from clipboard (File → Paste Diff)

## Requirements

- CMake 3.14+
- C++17 compiler
- OpenGL support

Dependencies (auto-fetched via CMake):
- GLFW 3.3.8
- Dear ImGui v1.90.4-docking

## Usage Tips

- Click files in the tree to view their changes
- Right-click files to open them or their folder
- Use the Commits tab to view repository history
- Apply hunks individually for granular control
- Set a different target directory to apply patches elsewhere

## License

Built with GLFW and Dear ImGui (see their respective licenses).
