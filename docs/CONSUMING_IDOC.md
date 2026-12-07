# Consuming iDoc

This guide is for teams who embed the iDoc engine in an application. It covers
building against the package, using the C ABI safely, and the limits and
guarantees you can rely on.

## 1. Building against iDoc

iDoc builds with CMake 3.20 or later and requires C++17 and zstd. The install
step exports the `iDoc` target and installs the public headers, along with
`ARCHITECTURE.md` and this guide under `share/doc/iDoc`.

Two things consumers must not do. Do not copy the module tree into an
application repository; the public headers are installed for that purpose. Do
not include headers from `modules/*/src`, which are private and may change.

The engine core and the C bridge build and pass the regression suite on Linux
with GCC and Clang. The DirectWrite text metrics, the platform file and recovery
code, and the managed host are Windows-specific. The Windows build was not
verified in the review that produced this package.

## 2. Choosing an interface

Use the C ABI (`idoc/capi/idoc_capi.h`) from any language that can call C, and
from managed hosts through P/Invoke. Use the C++ headers only from C++ code that
links the `iDoc` library directly. The C ABI is the stable surface; the C++
interfaces may change between versions.

## 3. Session lifecycle

Every document is held by a session. A session is created, used, and destroyed:

```c
#include <idoc/capi/idoc_capi.h>
#include <stdlib.h>
#include <string.h>

int write_greeting(void) {
    IDocSession s = idoc_session_create();
    if (!s) return IDOC_ERR_STATE;

    const char* text = "Hello from iDoc";
    int rc = idoc_session_set_text_n(s, text, strlen(text));
    if (rc == IDOC_OK) rc = idoc_session_save_n(s, L"C:\\out\\hello.idoc", 17);

    idoc_session_destroy(s);
    return rc;
}
```

A handle is valid from `idoc_session_create` until `idoc_session_destroy`. After
destruction the handle is stale. Calling any function with a stale or
never-issued handle returns `IDOC_ERR_ARG` and does not access memory. Destroying
a stale handle is also safe; it returns no value but sets the last error. A
handle is never reused for a different session while an older copy of it may
still be in use, because each reuse of a slot gets a new generation.

## 4. Strings and buffers

Prefer the length-prefixed variants, which end in `_n`. They take an explicit
length and reject a NULL pointer with a non-zero length, embedded NUL characters,
invalid UTF-8, and input larger than the documented limits. For UTF-8 the length
counts bytes; for paths it counts wide characters.

The NUL-terminated variants remain for compatibility. Pass a valid,
NUL-terminated string. Identifiers passed to these functions should not exceed
`IDOC_MAX_ID_BYTES` bytes; the NUL-terminated functions cannot check the length of
a buffer they are only given a pointer to, so this is a contract the caller must
meet. Callers own all input buffers, and iDoc never retains a pointer to them
after a call returns.

Functions that return text or identifiers use a two-step buffer protocol. Pass a
buffer and its capacity. If the capacity is too small, the function returns
`IDOC_ERR_BUFFER` and writes the required size, including the terminating NUL,
to `*needed`. Call again with a buffer of that size.

```c
unsigned long needed = 0;
int rc = idoc_session_get_text(s, NULL, 0, &needed);      /* IDOC_ERR_BUFFER, needed set */
char* buf = malloc(needed);
rc = idoc_session_get_text(s, buf, needed, &needed);      /* IDOC_OK */
```

Limits are declared in the header and are part of the contract:

| Constant | Value | Applies to |
|----------|-------|------------|
| `IDOC_MAX_TEXT_BYTES` | 64 MiB | Free text passed to `_n` functions |
| `IDOC_MAX_PATH_CHARS` | 32767 | Paths passed to `_n` functions |
| `IDOC_MAX_LABEL_BYTES` | 4096 | Hyperlink targets, comment authors, field names |
| `IDOC_MAX_ID_BYTES` | 256 | Identifiers passed to NUL-terminated functions |

## 5. Error handling

Every function returns an `IDocStatus` value. Zero means success. Negative values
are errors: `IDOC_ERR_ARG` for invalid arguments or handles, `IDOC_ERR_STATE` when
the operation is not valid in the current state, `IDOC_ERR_IO` for file failures,
`IDOC_ERR_INTEGRITY` when stored data fails validation, `IDOC_ERR_BUFFER` when an
output buffer is too small, `IDOC_ERR_RANGE` for out-of-range offsets or inputs
over a limit, and `IDOC_ERR_INTERNAL` for unexpected failures.

When a call fails, `idoc_last_error()` returns a short message for the most
recent failure on the calling thread. The pointer is valid until the next iDoc
call on that thread. Exceptions never cross the ABI boundary.

## 6. Threading

Handles may be used from any thread. Each session serialises its calls with an
internal lock, so calls on one session never run at the same time. Different
sessions are independent. Destroying a session while another thread is inside a
call on it is safe: the call completes against the session it started with, and
the session is released afterwards.

The session lock is not reentrant across the ABI. Do not call back into iDoc from
a callback that iDoc itself invokes during a call on the same session.

## 7. Opening untrusted documents

iDoc enforces limits on the size of documents it reads and on decompression. A
DOCX package may not exceed 1 GiB, and its entries may not declare more than
256 MiB each or more than 1 GiB in total when uncompressed. Deflate output is
refused as soon as it would exceed the size the package declares for the entry.
Malformed packages, duplicate entries, bad CRCs, and truncated streams are
rejected with a status code.

These limits bound memory use, not processing time. Parsing runs in the calling
process, and a document that is within the limits can still take a long time to
open. iDoc does not sandbox document parsing. If you open documents from
untrusted sources and need hard guarantees about CPU time or crash containment,
run the parser in a separate process.

## 8. Saving and recovery

`idoc_session_save` and `idoc_session_save_n` replace the target file atomically:
the new content is written to a temporary file beside it and then moved into
place. An interrupted save leaves the previous file intact.

On Windows, `idoc_session_autosave_journal` writes recovery copies that a later
session can recover with `idoc_session_recover_journal` after a crash. The
journal is not available on other platforms; the call returns an error there.

## 9. Compatibility

The existing `idoc_*` functions keep their signatures. The length-prefixed `_n`
variants were added alongside them, and new code should use those. The handle
encoding is opaque: do not depend on its bit layout, and do not store handles
across process boundaries.
