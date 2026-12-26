#pragma once

#include <string>

#include "office_model.h"

namespace office {

// Copy the Word template's presentation parts into a generated .docx. The
// generated document body remains the source; template text is never copied.
// Returns false for a malformed package or a template with no Word document.
bool ApplyDocxTemplate(const std::string& generated_bytes,
                       const std::string& template_bytes,
                       std::string& out_bytes,
                       CompatReport& report,
                       std::string& error);

}  // namespace office
