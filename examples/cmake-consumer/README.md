# CMake consumer

This example links `timecode::core` and renders LTC into an array owned by the caller. Its CTest check verifies that the render produces audio and advances the generator's sample position.

From the toolkit root, install the SDK and build the example against it.

```sh
cmake -S . -B build/sdk -DCMAKE_BUILD_TYPE=Release
cmake --build build/sdk --config Release
cmake --install build/sdk --config Release --prefix "$PWD/build/sdk-install"
cmake -S examples/cmake-consumer -B build/consumer-installed -DCMAKE_PREFIX_PATH="$PWD/build/sdk-install"
cmake --build build/consumer-installed --config Release
ctest --test-dir build/consumer-installed -C Release --output-on-failure
```

To test relocation, move the install prefix before configuring the example in a fresh build directory and pass the moved prefix as `CMAKE_PREFIX_PATH`. To exercise a custom header layout, configure the SDK with `-DCMAKE_INSTALL_INCLUDEDIR=sdk/headers` before installing it.

To test source embedding with `FetchContent`, point the example at the toolkit checkout.

```sh
cmake -S examples/cmake-consumer -B build/consumer-embedded -DTIMECODE_SOURCE_DIR="$PWD"
cmake --build build/consumer-embedded --config Release
ctest --test-dir build/consumer-embedded -C Release --output-on-failure
```
