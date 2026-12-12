# Project Engine - Syntax and Coding Rules

This document outlines the coding standards and syntax rules to be followed when contributing to or writing code for this repository.

## Global Rules
*(Rules that apply universally across all sub-projects)*
- **Brace Style:** Always place opening curly braces `{` on the next line (Allman style), instead of on the same line as the statement. This applies to functions, classes, `if` statements, `for`/`while` loops, etc.
- **No Single-Line Blocks:** Always use braces for control flow statements (`if`, `for`, `while`), even if they only contain a single line. Do not use short forms like `if (statement) return;`.
- **Descriptive Variable Names:** Do not use shortened or single-letter variable names (e.g., `w` for `window`, `dt` for `deltaTime`). Always use full, descriptive names to maximize code readability.

## Ghost Engine (`ghost-engine-source/`)
*(Rules specific to the core engine architecture)*
- Add Ghost Engine specific rules here...

## BendGUI (`project-gui/bend-gui-source/`)
*(Rules specific to the UI library/framework)*
- Add BendGUI specific rules here...
