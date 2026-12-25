# Contributing to AnchorDB

Thank you for your interest in contributing to AnchorDB! Whether you are reporting a bug, proposing an LSM/WiscKey storage engine optimization, improving documentation, or submitting a pull request, your contributions are welcome.

## Code of Conduct

This project and everyone participating in it is governed by our [Code of Conduct](CODE_OF_CONDUCT.md). By participating, you are expected to uphold this code.

## How Can I Contribute?

### Reporting Bugs

Before creating a bug report, please check existing issues to avoid duplicates. When opening a bug report, include:

- A clear, descriptive title summarizing the issue.
- Steps to reproduce the behavior, including a minimal code snippet or workload configuration if applicable.
- Expected vs. actual behavior (including any crash logs, stack traces, or assertion failures).
- Environment details (OS, compiler version, CMake version, and hardware/filesystem setup).

### Suggesting Enhancements or Architecture Changes

For new features, LSM-tree or value-log layout changes, or performance optimizations, please open an issue first to discuss your idea before writing large amounts of code. This ensures alignment with AnchorDB's design goals and avoids duplicated effort.

### Development Workflow

1. **Fork the repository** and create a new branch from `main`:

```bash
    git checkout -b fix/yout-issue-name
```

2. **Configure and build the project** using CMake:

```bash
    cmake --preset <default/windows>
```

3. **Write or update GoogleTest unit tests** covering your bug fix or new feature.
4. **Run the test suite** via CTest to ensure all tests pass without regressions:

```bash
   ctest --test-dir build/<linux/windows> --output-on-failure
```

5. **Commit your changes** with clear, concise commit messages explaining why the change was made.
6. **Open a Pull Request** targeting `main` and link any related issues.

### Coding Standards

To keep the codebase maintainable and performant, please follow these guidelines:

- **C++20 Standard:** Write clean, modern C++20 following the project's existing naming and formatting conventions (run `clang-format` if a `.clang-format` file is present).
- **Safety & Performance:** Avoid unnecessary heap allocations on hot paths, manage resource lifetimes cleanly using RAII, and ensure thread safety where concurrent access occurs.
- **Documentation:** Update inline comments or `README.md` if your change affects public APIs, configuration flags, or on-disk formats.

### License

By contributing to AnchorDB, you agree that your contributions will be licensed under the `Apache License 2.0` (see [LICENSE](LICENSE) for details).
