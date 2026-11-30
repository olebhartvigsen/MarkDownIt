// Editing one scalar value of a JSON file as text (plan:
// .hermes/plans/completed/2026-11-29_170614-editable-csv-and-json.md, slice 2).
//
// The buffer of a .json document holds the pretty body the viewer draws
// inside its synthetic fence, so an edit is a splice into those bytes and
// nothing else. This module answers the one question the typing path has:
// given the buffer text, the caret and the typed bytes, what splice puts
// the bytes in the value token the caret is in, and where the caret goes
// after it.
//
// It is pure text in, splice out. No TextBuffer, no Document, no window, so
// the decisions are testable and both ports get the same answer.
//
// The rule per kind, because a JSON value has no valid intermediate
// spelling and the document must keep parsing on every keystroke:
//
// - A string keeps its quotes and its escapes. Typed bytes go in at the
//   caret as escaped text (a typed `"` becomes `\"`), so the escapes the
//   file already wrote are never re-encoded and no other byte moves.
// - A number takes typed bytes only when the token stays a complete JSON
//   number, so `12a` is refused. A typed value at the number's first byte
//   retypes the number (one splice, one undo step), because a reader who
//   clicks a value and types means the new value. A number cannot be
//   assembled from an empty token: an intermediate form such as `1.` is not
//   JSON, so a decimal is retyped as a whole.
// - A literal has no intermediate spelling either, so a literal is chosen by
//   its first letter: t, f and n set true, false and null. Typing the whole
//   word works too, and any other keystroke in a literal is refused.
//
// Every planned splice is checked once more by parsing the edited body, so
// the editor never writes bytes that stop the document parsing. The save
// gate (DocumentController::CanSave) repeats the check for a damaged file.
//
// STATUS 2026-11-30, owner's decision: the structural planners below
// (ContainerAt, AddMember, AddElement, RemoveMember, RemoveElement,
// MemberKey) have no product caller. A .json is edited in the source view, so
// the rendered tree is a view and the six commands that used these planners
// left both surfaces. They are kept as an unused seam, not deleted, and the
// owner chose that deliberately: the day the tree offers a structural edit
// again, the rules above are the ones it must obey. They are exercised only
// by tests/jsonedit_test.cpp, which is why they cannot rot unnoticed. Validate
// is live: DocumentController::CanSave calls it on every save.

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "json.h"

namespace jsonedit {

// One splice the caller applies: replace [offset, offset + length) with text,
// then put the caret at `caret`.
struct Splice {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    std::string text;
    std::uint32_t caret = 0;
};

// The token the caret sits in: a string, a number, a literal or an object
// key. A string and a key own the bytes between their quotes, so the caret
// must be strictly inside them; a number and a literal also own their edges,
// so a caret at the end of `1` appends to it. A key is a string that names a
// member, so typing in one is a rename, planned and validated like any other
// token edit.
bool ValueTokenAt(const std::string& utf8Text, std::uint32_t at,
                  json::Token* out);

// The bytes of one string fragment as they go between the quotes: the two
// bytes that have to be escaped are escaped, and a control byte becomes its
// short or \u form.
std::string EscapeFragment(const std::string& typed);

// A typed string at the caret of a value token or a key. False when the
// caret is not in a scalar or key token, when the caret would split a
// character, when the typed bytes would leave the body unparsable, or when
// a key edit would leave two members of one object with the same name.
bool Insert(const std::string& utf8Text, std::uint32_t caret,
            const std::string& typed, Splice* out);

// One character before / after the caret, removed. Inside a string or a key
// an escape sequence is one character, so `\n` and `\u00e9` go as a unit and
// a UTF-8 code point is never split. A key edit is held to the same two
// rules Insert follows: the body parses and the object's keys stay distinct.
bool DeleteBefore(const std::string& utf8Text, std::uint32_t caret,
                  Splice* out);
bool DeleteAfter(const std::string& utf8Text, std::uint32_t caret,
                 Splice* out);

// One container the planner can act on: an object or an array, with the byte
// range of each member (from its key's quote) or element, in file order.
struct Container {
    bool isObject = false;
    std::uint32_t open = 0;   // the { or [
    std::uint32_t close = 0;  // the matching } or ]
    int depth = 0;            // 0 for the root
    std::vector<std::pair<std::uint32_t, std::uint32_t>> children;
};

// The innermost object or array that holds `at` in the buffer, with its
// members and elements. False when the caret is not inside a container (a
// document whose body is one scalar). This is the planner's addressing: it
// reads the same tokens the view does, so a structural edit names a place in
// the pretty text and nothing else.
bool ContainerAt(const std::string& utf8Text, std::uint32_t at, Container* out);

// A member added after the last one of the object that holds the caret, or the
// array's twin. Both start the new value as `null`, and each puts the caret
// where the reader's next keystroke goes: a member starts with an empty key
// and the caret between its quotes, so the name is typed in one run, and an
// element puts the caret on the value, where a typed number or keyword names
// it. An empty `{}` or `[]` becomes a two line container. One splice, and the
// body re-parses before the splice is handed back (plan slice 6).
bool AddMember(const std::string& utf8Text, std::uint32_t at, Splice* out);
bool AddElement(const std::string& utf8Text, std::uint32_t at, Splice* out);

// The member or element the caret is in, removed with the comma that keeps the
// remaining list valid: the line goes, and with the last of two or more, the
// comma before it does. The only child leaves an empty container on one line.
bool RemoveMember(const std::string& utf8Text, std::uint32_t at, Splice* out);
bool RemoveElement(const std::string& utf8Text, std::uint32_t at, Splice* out);

// The key token of the member the caret is in, so a rename can start: the
// command puts the caret just inside the key's first quote and the reader
// types, which is the same planned token edit a scalar gets. False when the
// caret is in an array, on the object's own braces, or outside a container.
bool MemberKey(const std::string& utf8Text, std::uint32_t at,
               json::Token* out);

// Whether a .json buffer may be written: the fence body parses. When it does
// not, `error` is the parser's own sentence, line and column included, and
// the save is refused rather than writing bytes that are not JSON (decision
// D4). A body that parses but is not the one-value-per-line shape is not a
// refusal: the view falls back to the raw fence and the bytes are still the
// reader's.
bool Validate(const std::string& utf8Text, std::string* error);

}  // namespace jsonedit
