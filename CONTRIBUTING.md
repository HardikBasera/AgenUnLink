# Contributing

Bug reports and ideas are welcome as [issues](https://github.com/HardikBasera/AgenUnLink/issues/new/choose). Questions belong in
[Discussions](https://github.com/HardikBasera/AgenUnLink/discussions). Report security problems privately, see [SECURITY.md](SECURITY.md).

The [Code of Conduct](CODE_OF_CONDUCT.md) applies everywhere here.

## Changing the code

You need Unreal Engine 5.8, Visual Studio 2022 with the C++ tools, and Node.js 20 or newer.

1. Fork this repository and clone the fork into `Plugins\AgenUnLink` of a C++ project.
2. Build the project and try your change in the editor.
3. Open a pull request against `main`. One change per pull request, with a sentence on what you tried.

`Source/AgenUnLinkCore` holds the logic without the editor, `Source/AgenUnLinkEditor` the pages and tools. `Node` holds the sources of the two helper
programs; the editor runs the built copies in `Helpers`. If you change `Node`, say so in the pull request, and the helpers are built again.

By contributing you agree that your work is under the [Apache License 2.0](LICENSE).
