# Decision 0001: Keep the `.gnr` language, with limits

Status: **Accepted** (November 2026)

## Question

Gungnir applications are written in `.gnr`. The language compiles to C++23,
and that C++ compiles to a native executable. Is the language worth what it
costs to maintain, or should Gungnir become a plain C++ library?

## What the language costs

Measured on `main` in November 2026:

| Area | Lines |
| --- | --- |
| Compiler (`src/language`, `include/gungnir/language`) | ~16,000 |
| CLI and language server (`src/cli`, `tools`) | ~2,500 |
| Language and compiler tests | ~6,200 |
| Runtime: HTTP, ORM, adapters, etc. (for comparison) | ~67,000 |

- About 19% of the source and 14% of commit subjects relate to the compiler.
- Every runtime feature that users can call needs language support too:
  parsing, type checking, lowering, diagnostics, documentation and editor
  support.
- Builds have two stages (`.gnr` to C++, then C++ to native code). Compile
  times are slower than for a plain C++ library.
- Few people know the language, so contributors and users have to learn it
  first.

## What the language provides

- **Checks a C++ library cannot do.** Routes, models, validation rules,
  middleware and policies are checked when the application is compiled. The
  user gets a `GNRxxxx` diagnostic that points at their own source line, not a
  template error.
- **Generated metadata instead of reflection.** C++23 has no reflection. The
  compiler generates ORM attributes, relationships and serialization metadata.
  Without the language, users would write all of that by hand.
- **Debugging stays in the user's source.** The generated C++ contains
  `#line` directives, so compiler errors and debuggers point at `.gnr` lines.
- **It is what makes Gungnir different.** Without the language, Gungnir is a
  new C++ web framework competing with more mature ones, with ten weeks of
  history.

## Decision

Keep `.gnr` as the main way to write applications, under these rules:

1. **Freeze the syntax for 1.x.** New framework features arrive as native C++
   APIs first. `.gnr` code reaches them through existing call and declaration
   syntax. New syntax is added only when it removes boilerplate that users
   actually hit, and it needs its own changelog entry.
2. **Keep the C++ API a complete alternative.** The native API (contract
   `1.0`, ABI epoch `1`) stays public and documented. Anything you can do in
   `.gnr` must also be possible in C++, so users are never stuck when the
   language lacks something.
3. **Errors always point at `.gnr` source.** A compiler error, runtime crash or
   debugger stop in generated code must map back to a `.gnr` line. A failure
   to map is a bug.
4. **The compiler uses the same CI rules as the runtime:** the full test
   suite, warnings as errors, and the fuzzers.

## When to revisit

Revisit this decision at the 2.0 planning point, or earlier if either of these
happens:

- Compiler work takes more than about a third of maintenance (measured by
  commits or changed lines over a quarter).
- Most real applications are written mainly against the C++ API.

If either happens, the fallback is to shrink `.gnr` down to declarations that
generate metadata: models, routes and validation. Behaviour would move to
C++, so the language keeps its checking and metadata value at a much smaller
size.
