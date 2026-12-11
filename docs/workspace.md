# Setting up your workspace

You build `payd` in your own repository, milestone by milestone, against
the tests in this one. Your workspace uses the same build files as this one.
Copy them once, then copy each milestone's tests when you start it.

## What you need

- **CMake 3.25+** and **Ninja** (optional, but faster).
- **A C++20 compiler:** GCC 13+, Clang 17+, Apple Clang 15+ (Xcode 15), or
  Visual Studio 2022 with the C++ workload.
- **Git.** CMake downloads the dependencies on the first configure, so that
  step needs network access.

## Create it

### Linux and macOS

```sh
git clone https://github.com/javedshaik1228/payd-cpp.git ~/code/payd-cpp-ref
mkdir -p ~/code/payd-cpp/{cmake,include/payd,src,tests,app}
cd ~/code/payd-cpp && git init
cp ~/code/payd-cpp-ref/CMakeLists.txt ~/code/payd-cpp-ref/.gitignore .
cp ~/code/payd-cpp-ref/cmake/*.cmake cmake/
cp ~/code/payd-cpp-ref/tests/m1_money_test.cpp tests/
```

### Windows (PowerShell)

```powershell
git clone https://github.com/javedshaik1228/payd-cpp.git $HOME\code\payd-cpp-ref
New-Item -ItemType Directory -Force $HOME\code\payd-cpp\cmake, $HOME\code\payd-cpp\include\payd, $HOME\code\payd-cpp\src, $HOME\code\payd-cpp\tests, $HOME\code\payd-cpp\app
Set-Location $HOME\code\payd-cpp; git init
Copy-Item $HOME\code\payd-cpp-ref\CMakeLists.txt, $HOME\code\payd-cpp-ref\.gitignore .
Copy-Item $HOME\code\payd-cpp-ref\cmake\*.cmake cmake\
Copy-Item $HOME\code\payd-cpp-ref\tests\m1_money_test.cpp tests\
```

The `CMakeLists.txt` lists the source files each milestone needs, so your
files must have the same names as the reference's: each guide lists them.

## Build one milestone at a time

`PAYD_MILESTONE` says how far to build. Start at 1:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DPAYD_MILESTONE=1
cmake --build build
ctest --test-dir build --output-on-failure
```

When a milestone's tests pass, commit, copy the next milestone's tests,
and reconfigure with the next number. From milestone 3 on, also copy
`tests/fakes.hpp`.

## While you work

- Run `ctest -R <name>` to run a subset, or the test binary directly:
  `./build/test_m2 --gtest_filter='Ledger.Post*'`.
- Build with `-DPAYD_SANITIZE=thread` once your concurrent code compiles,
  and with `address,undefined` before you call a milestone done. They're
  the C++ equivalent of `go test -race`, and they catch what tests don't.
- Turn warnings into errors with `-DPAYD_WERROR=ON`. CI does this.
- Stuck? The reference is in this repo. Read the header first: often the
  API is the hint you need.
