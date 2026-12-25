#pragma once

#include <string>

namespace testdata {

// A representative AI-generated work answer. It contains the constructs that
// professional document handoff needs: headings, formatted prose, a table and
// an equation written as literal text.
inline std::string AiDocumentMarkdown() {
    return "# Project brief\n\n"
           "The assistant recommends **option B** for the first pilot. "
           "The estimate uses $E = m c^2$ as the explanatory example.\n\n"
           "## Risks\n\n"
           "- Data must stay local.\n"
           "- The customer needs a Word copy.\n\n"
           "| Option | Cost | Decision |\n"
           "|---|---:|---|\n"
           "| A | 120 | Defer |\n"
           "| B | 150 | Start |\n\n"
           "The next review is [Tuesday](https://example.com/review).\n";
}

}  // namespace testdata
