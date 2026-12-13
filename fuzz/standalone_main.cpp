/**
 * @file standalone_main.cpp
 * @brief Driver for fuzz harnesses on toolchains without a libFuzzer runtime.
 *
 * The harnesses only define LLVMFuzzerTestOneInput; the engine supplies main().
 * Apple clang accepts -fsanitize=fuzzer at compile time but does not ship
 * libclang_rt.fuzzer_*, so this file keeps the same targets buildable and
 * runnable there: it calls the entry point once per file argument (or once for
 * stdin). The mutation loop is what you give up, not the ability to run inputs.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

std::vector<std::uint8_t> read_all(std::FILE* stream) {
  std::vector<std::uint8_t> buffer;
  std::uint8_t chunk[4096];
  for (;;) {
    const std::size_t read = std::fread(chunk, 1, sizeof(chunk), stream);
    if (read == 0) {
      break;
    }
    buffer.insert(buffer.end(), chunk, chunk + read);
  }
  return buffer;
}

}  // namespace

int main(int argc, char** argv) {
  // Accept and ignore libFuzzer-style flags (-max_total_time=60, ...) so a
  // command line written for a real fuzzing run still replays the inputs here
  // instead of treating "-max_total_time=60" as a file name.
  std::vector<const char*> paths;
  bool warned_about_flags = false;
  for (int index = 1; index < argc; ++index) {
    if (argv[index][0] == '-') {
      if (!warned_about_flags) {
        std::fprintf(stderr, "standalone driver: ignoring engine flags; each input is executed once\n");
        warned_about_flags = true;
      }
      continue;
    }
    paths.push_back(argv[index]);
  }

  if (paths.empty()) {
    const std::vector<std::uint8_t> input = read_all(stdin);
    return LLVMFuzzerTestOneInput(input.data(), input.size());
  }

  std::size_t processed = 0;
  for (const char* path : paths) {
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
      // A libFuzzer command line names a writable corpus directory first, and
      // that directory may not exist yet outside CI. Skipping it keeps the same
      // command line usable here; the seed directory next to it still runs.
      std::fprintf(stderr, "standalone driver: skipping %s\n", path);
      continue;
    }
    const std::vector<std::uint8_t> input = read_all(file);
    std::fclose(file);
    ++processed;
    const int result = LLVMFuzzerTestOneInput(input.data(), input.size());
    if (result != 0) {
      return result;
    }
  }
  if (processed == 0) {
    std::fprintf(stderr, "standalone driver: no input could be read\n");
    return 1;
  }
  return 0;
}
