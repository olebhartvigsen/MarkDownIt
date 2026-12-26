#include "docx_template.h"

#include "miniz.h"
#include "pugixml.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace office {
namespace {

using Parts = std::map<std::string, std::string>;

const mz_ulong kArchiveFlags = 0;
const MZ_TIME_T kEntryTimestamp = static_cast<MZ_TIME_T>(315619200);

bool ReadParts(const std::string& bytes, Parts& parts, std::string& error) {
    mz_zip_archive archive;
    std::memset(&archive, 0, sizeof(archive));
    if (mz_zip_reader_init_mem(&archive, bytes.data(), bytes.size(),
                               kArchiveFlags) != MZ_TRUE) {
        error = "The Word file is not a readable .docx package.";
        return false;
    }

    const mz_uint count = mz_zip_reader_get_num_files(&archive);
    for (mz_uint index = 0; index < count; ++index) {
        mz_zip_archive_file_stat stat;
        if (mz_zip_reader_file_stat(&archive, index, &stat) != MZ_TRUE ||
            mz_zip_reader_is_file_a_directory(&archive, index) == MZ_TRUE) {
            mz_zip_reader_end(&archive);
            error = "The Word file contains an unreadable package entry.";
            return false;
        }
        std::string body(static_cast<std::size_t>(stat.m_uncomp_size), '\0');
        if (!body.empty() &&
            mz_zip_reader_extract_to_mem(&archive, index, &body[0], body.size(),
                                         0) != MZ_TRUE) {
            mz_zip_reader_end(&archive);
            error = "The Word file contains an unreadable package entry.";
            return false;
        }
        parts[stat.m_filename] = std::move(body);
    }
    mz_zip_reader_end(&archive);
    return true;
}

bool WriteParts(const Parts& parts, std::string& out_bytes, std::string& error) {
    mz_zip_archive archive;
    std::memset(&archive, 0, sizeof(archive));
    if (mz_zip_writer_init_heap(&archive, 0, 0) != MZ_TRUE) {
        error = "Cannot start the Word package writer.";
        return false;
    }
    MZ_TIME_T timestamp = kEntryTimestamp;
    for (const auto& item : parts) {
        if (mz_zip_writer_add_mem_ex_v2(
                &archive, item.first.c_str(), item.second.data(), item.second.size(),
                nullptr, 0, MZ_DEFAULT_LEVEL, 0, 0, &timestamp, nullptr, 0,
                nullptr, 0) != MZ_TRUE) {
            mz_zip_writer_end(&archive);
            error = "Cannot add " + item.first + " to the Word package.";
            return false;
        }
    }
    void* buffer = nullptr;
    std::size_t size = 0;
    if (mz_zip_writer_finalize_heap_archive(&archive, &buffer, &size) != MZ_TRUE) {
        mz_zip_writer_end(&archive);
        error = "Cannot finish the Word package.";
        return false;
    }
    out_bytes.assign(static_cast<const char*>(buffer), size);
    mz_free(buffer);
    mz_zip_writer_end(&archive);
    return !out_bytes.empty();
}

bool LoadXml(const Parts& parts, const std::string& path,
             pugi::xml_document& out) {
    const auto found = parts.find(path);
    return found != parts.end() &&
           out.load_buffer(found->second.data(), found->second.size(),
                           pugi::parse_default);
}

std::string SaveXml(const pugi::xml_document& document) {
    std::ostringstream stream;
    document.save(stream, "", pugi::format_raw, pugi::encoding_utf8);
    return stream.str();
}

std::string DirectoryOf(const std::string& path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string FileNameOf(const std::string& path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string ResolvePart(const std::string& owner, const std::string& target) {
    std::vector<std::string> segments;
    const std::string package_target =
        !target.empty() && target[0] == '/' ? target.substr(1) : target;
    const std::string base = !target.empty() && target[0] == '/'
        ? std::string() : DirectoryOf(owner);
    const std::string combined = base.empty()
        ? package_target : base + "/" + package_target;
    std::size_t start = 0;
    while (start <= combined.size()) {
        const std::size_t slash = combined.find('/', start);
        const std::string part = combined.substr(
            start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!part.empty() && part != ".") {
            if (part == "..") {
                if (segments.empty()) return std::string();
                segments.pop_back();
            } else {
                segments.push_back(part);
            }
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    std::string out;
    for (const std::string& segment : segments) {
        if (!out.empty()) out += '/';
        out += segment;
    }
    return out;
}

std::string RelationshipPath(const std::string& part) {
    const std::string directory = DirectoryOf(part);
    return (directory.empty() ? std::string() : directory + "/") + "_rels/" +
           FileNameOf(part) + ".rels";
}

bool EndsWith(const std::string& value, const std::string& suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool IsStyleDependency(const std::string& type, const std::string& id,
                       const std::set<std::string>& section_ids) {
    if (EndsWith(type, "/settings") || EndsWith(type, "/fontTable") ||
        EndsWith(type, "/theme") || EndsWith(type, "/webSettings") ||
        EndsWith(type, "/footnotes") || EndsWith(type, "/endnotes"))
        return true;
    return (EndsWith(type, "/header") || EndsWith(type, "/footer")) &&
           section_ids.find(id) != section_ids.end();
}

void CollectRelationshipIds(const pugi::xml_node& node,
                            std::set<std::string>& ids) {
    const pugi::xml_attribute id = node.attribute("r:id");
    if (id) ids.insert(id.value());
    for (const pugi::xml_node child : node.children())
        CollectRelationshipIds(child, ids);
}

void ReplaceRelationshipIds(pugi::xml_node node,
                            const std::map<std::string, std::string>& replacements) {
    pugi::xml_attribute id = node.attribute("r:id");
    if (id) {
        const auto found = replacements.find(id.value());
        if (found != replacements.end()) id = found->second.c_str();
    }
    for (pugi::xml_node child : node.children())
        ReplaceRelationshipIds(child, replacements);
}

void AppendStyleFallbacks(pugi::xml_document& template_styles,
                          const pugi::xml_document& generated_styles) {
    pugi::xml_node target = template_styles.child("w:styles");
    const pugi::xml_node source = generated_styles.child("w:styles");
    std::set<std::string> ids;
    for (const pugi::xml_node style : target.children("w:style"))
        ids.insert(style.attribute("w:styleId").value());
    for (const pugi::xml_node style : source.children("w:style")) {
        if (ids.insert(style.attribute("w:styleId").value()).second)
            target.append_copy(style);
    }
    if (!target.child("w:docDefaults") && source.child("w:docDefaults"))
        target.insert_copy_before(source.child("w:docDefaults"), target.first_child());
}

bool CopyPartAndDependencies(const Parts& template_parts, Parts& output,
                             const std::string& part,
                             std::set<std::string>& copied,
                             std::string& error) {
    if (part.empty()) {
        error = "The Word template has a relationship with an invalid target.";
        return false;
    }
    if (!copied.insert(part).second) return true;
    const auto found = template_parts.find(part);
    if (found == template_parts.end()) {
        error = "The Word template is missing package part: " + part;
        return false;
    }
    output[part] = found->second;

    const std::string rel_path = RelationshipPath(part);
    const auto rel_found = template_parts.find(rel_path);
    if (rel_found == template_parts.end()) return true;
    output[rel_path] = rel_found->second;
    pugi::xml_document rels;
    if (!rels.load_buffer(rel_found->second.data(), rel_found->second.size(),
                          pugi::parse_default)) {
        error = "The Word template has invalid relationships for " + part + ".";
        return false;
    }
    for (const pugi::xml_node relation : rels.child("Relationships").children("Relationship")) {
        if (relation.attribute("TargetMode") &&
            std::string(relation.attribute("TargetMode").value()) == "External")
            continue;
        const std::string target = ResolvePart(part, relation.attribute("Target").value());
        if (!CopyPartAndDependencies(template_parts, output, target,
                                     copied, error))
            return false;
    }
    return true;
}

void MergeContentTypeForPart(pugi::xml_document& output_types,
                             const pugi::xml_document& template_types,
                             const std::string& part) {
    pugi::xml_node output = output_types.child("Types");
    pugi::xml_node source = template_types.child("Types");
    const std::string package_part = "/" + part;
    bool has_override = false;
    for (const pugi::xml_node item : output.children("Override")) {
        if (std::string(item.attribute("PartName").value()) == package_part) {
            has_override = true;
            break;
        }
    }
    if (!has_override) {
        for (const pugi::xml_node item : source.children("Override")) {
            if (std::string(item.attribute("PartName").value()) == package_part) {
                output.append_copy(item);
                return;
            }
        }
    }
    const std::size_t dot = part.find_last_of('.');
    if (dot == std::string::npos) return;
    const std::string extension = part.substr(dot + 1);
    for (const pugi::xml_node item : output.children("Default")) {
        if (std::string(item.attribute("Extension").value()) == extension) return;
    }
    for (const pugi::xml_node item : source.children("Default")) {
        if (std::string(item.attribute("Extension").value()) == extension) {
            output.append_copy(item);
            return;
        }
    }
}

int NumberAttribute(const pugi::xml_node& node, const char* name) {
    const pugi::xml_attribute attribute = node.attribute(name);
    if (!attribute) return -1;
    char* end = nullptr;
    const long value = std::strtol(attribute.value(), &end, 10);
    return end && *end == 0 && value >= 0 && value <= 2147483647L
        ? static_cast<int>(value) : -1;
}

void CollectNumberingIds(const pugi::xml_node& root,
                         std::set<int>& abstract_ids,
                         std::set<int>& number_ids) {
    for (const pugi::xml_node abstract_num : root.children("w:abstractNum")) {
        const int id = NumberAttribute(abstract_num, "w:abstractNumId");
        if (id >= 0) abstract_ids.insert(id);
    }
    for (const pugi::xml_node number : root.children("w:num")) {
        const int id = NumberAttribute(number, "w:numId");
        if (id >= 0) number_ids.insert(id);
    }
}

void RewriteNumberingReferences(pugi::xml_node node,
                                const std::map<int, int>& abstract_ids,
                                const std::map<int, int>& number_ids) {
    if (std::strcmp(node.name(), "w:abstractNum") == 0) {
        pugi::xml_attribute id = node.attribute("w:abstractNumId");
        const int old_id = id ? NumberAttribute(node, "w:abstractNumId") : -1;
        const auto found = abstract_ids.find(old_id);
        if (id && found != abstract_ids.end()) id = std::to_string(found->second).c_str();
    } else if (std::strcmp(node.name(), "w:num") == 0) {
        pugi::xml_attribute id = node.attribute("w:numId");
        const int old_id = id ? NumberAttribute(node, "w:numId") : -1;
        const auto found = number_ids.find(old_id);
        if (id && found != number_ids.end()) id = std::to_string(found->second).c_str();
    } else if (std::strcmp(node.name(), "w:abstractNumId") == 0) {
        pugi::xml_attribute value = node.attribute("w:val");
        const int old_id = value ? NumberAttribute(node, "w:val") : -1;
        const auto found = abstract_ids.find(old_id);
        if (value && found != abstract_ids.end()) value = std::to_string(found->second).c_str();
    } else if (std::strcmp(node.name(), "w:numId") == 0) {
        pugi::xml_attribute value = node.attribute("w:val");
        const int old_id = value ? NumberAttribute(node, "w:val") : -1;
        const auto found = number_ids.find(old_id);
        if (value && found != number_ids.end()) value = std::to_string(found->second).c_str();
    }
    for (pugi::xml_node child : node.children())
        RewriteNumberingReferences(child, abstract_ids, number_ids);
}

int HighestId(const std::set<int>& ids) {
    return ids.empty() ? -1 : *ids.rbegin();
}

bool MergeNumbering(const Parts& template_parts, const Parts& generated_parts,
                    Parts& output, pugi::xml_document& generated_document,
                    pugi::xml_document& generated_styles,
                    std::set<std::string>& copied_parts,
                    std::string& error) {
    const auto template_found = template_parts.find("word/numbering.xml");
    if (template_found == template_parts.end()) return true;

    const auto generated_found = generated_parts.find("word/numbering.xml");
    pugi::xml_document template_numbering;
    if (!template_numbering.load_buffer(template_found->second.data(),
                                        template_found->second.size(),
                                        pugi::parse_default)) {
        error = "The Word template has invalid numbering metadata.";
        return false;
    }
    pugi::xml_document generated_numbering;
    if (generated_found != generated_parts.end() &&
        !generated_numbering.load_buffer(generated_found->second.data(),
                                         generated_found->second.size(),
                                         pugi::parse_default)) {
        error = "The generated Word numbering metadata is invalid.";
        return false;
    }

    pugi::xml_node template_root = template_numbering.child("w:numbering");
    if (!template_root) {
        error = "The Word template has no numbering root.";
        return false;
    }
    pugi::xml_node generated_root = generated_numbering.child("w:numbering");
    if (!generated_root) return true;

    std::set<int> template_abstract_ids;
    std::set<int> template_number_ids;
    std::set<int> generated_abstract_ids;
    std::set<int> generated_number_ids;
    CollectNumberingIds(template_root, template_abstract_ids, template_number_ids);
    CollectNumberingIds(generated_root, generated_abstract_ids, generated_number_ids);

    std::map<int, int> abstract_map;
    std::map<int, int> number_map;
    int next_abstract = HighestId(template_abstract_ids) + 1;
    int next_number = std::max(1, HighestId(template_number_ids) + 1);
    for (const int id : generated_abstract_ids) abstract_map[id] = next_abstract++;
    for (const int id : generated_number_ids) number_map[id] = next_number++;

    RewriteNumberingReferences(generated_root, abstract_map, number_map);
    RewriteNumberingReferences(generated_document.child("w:document"),
                               abstract_map, number_map);
    RewriteNumberingReferences(generated_styles.child("w:styles"),
                               abstract_map, number_map);

    pugi::xml_node first_number = template_root.child("w:num");
    pugi::xml_node cleanup = template_root.child("w:numIdMacAtCleanup");
    pugi::xml_node abstract_anchor = first_number ? first_number : cleanup;
    for (const pugi::xml_node abstract_num : generated_root.children("w:abstractNum")) {
        if (abstract_anchor)
            template_root.insert_copy_before(abstract_num, abstract_anchor);
        else
            template_root.append_copy(abstract_num);
    }
    for (const pugi::xml_node number : generated_root.children("w:num")) {
        if (cleanup)
            template_root.insert_copy_before(number, cleanup);
        else
            template_root.append_copy(number);
    }

    if (!CopyPartAndDependencies(template_parts, output, "word/numbering.xml",
                                 copied_parts, error))
        return false;
    output["word/numbering.xml"] = SaveXml(template_numbering);
    return true;
}

void CollectReferencedNumberIds(const pugi::xml_node& node,
                                std::set<int>& ids) {
    if (std::strcmp(node.name(), "w:numId") == 0) {
        const int id = NumberAttribute(node, "w:val");
        if (id > 0) ids.insert(id);
    }
    for (const pugi::xml_node child : node.children())
        CollectReferencedNumberIds(child, ids);
}

bool NumberingReferencesResolve(const pugi::xml_document& document,
                                const pugi::xml_document& styles,
                                const Parts& parts,
                                std::string& error) {
    const auto numbering = parts.find("word/numbering.xml");
    if (numbering == parts.end()) return true;
    pugi::xml_document parsed;
    if (!parsed.load_buffer(numbering->second.data(), numbering->second.size(),
                            pugi::parse_default)) {
        error = "The merged Word numbering metadata is invalid.";
        return false;
    }
    std::set<int> abstract_ids;
    std::set<int> number_ids;
    CollectNumberingIds(parsed.child("w:numbering"), abstract_ids, number_ids);
    std::set<int> refs;
    CollectReferencedNumberIds(document.child("w:document"), refs);
    CollectReferencedNumberIds(styles.child("w:styles"), refs);
    for (const int id : refs) {
        if (number_ids.find(id) == number_ids.end()) {
            error = "The Word template refers to missing list numbering " +
                    std::to_string(id) + ".";
            return false;
        }
    }
    return true;
}

bool IsPresentWordDocument(const Parts& parts) {
    return parts.find("word/document.xml") != parts.end() &&
           parts.find("word/_rels/document.xml.rels") != parts.end() &&
           parts.find("word/styles.xml") != parts.end();
}

}  // namespace

bool ApplyDocxTemplate(const std::string& generated_bytes,
                       const std::string& template_bytes,
                       std::string& out_bytes,
                       CompatReport& report,
                       std::string& error) {
    (void)report;
    out_bytes.clear();
    error.clear();
    Parts generated;
    Parts template_parts;
    if (!ReadParts(generated_bytes, generated, error)) return false;
    if (!ReadParts(template_bytes, template_parts, error)) return false;
    if (!IsPresentWordDocument(generated) || !IsPresentWordDocument(template_parts)) {
        error = "The selected Word template is not a complete .docx package.";
        return false;
    }

    pugi::xml_document generated_document;
    pugi::xml_document template_document;
    pugi::xml_document generated_rels;
    pugi::xml_document template_rels;
    pugi::xml_document generated_styles;
    pugi::xml_document template_styles;
    pugi::xml_document generated_types;
    pugi::xml_document template_types;
    if (!LoadXml(generated, "word/document.xml", generated_document) ||
        !LoadXml(template_parts, "word/document.xml", template_document) ||
        !LoadXml(generated, "word/_rels/document.xml.rels", generated_rels) ||
        !LoadXml(template_parts, "word/_rels/document.xml.rels", template_rels) ||
        !LoadXml(generated, "word/styles.xml", generated_styles) ||
        !LoadXml(template_parts, "word/styles.xml", template_styles) ||
        !LoadXml(generated, "[Content_Types].xml", generated_types) ||
        !LoadXml(template_parts, "[Content_Types].xml", template_types)) {
        error = "The selected Word template has invalid XML.";
        return false;
    }

    if (!generated_rels.child("Relationships") ||
        !template_rels.child("Relationships") ||
        !generated_styles.child("w:styles") ||
        !template_styles.child("w:styles") ||
        !generated_types.child("Types") || !template_types.child("Types")) {
        error = "The selected Word template is missing package metadata.";
        return false;
    }

    pugi::xml_node generated_body = generated_document.child("w:document").child("w:body");
    const pugi::xml_node template_body = template_document.child("w:document").child("w:body");
    const pugi::xml_node template_section = template_body.child("w:sectPr");
    if (!generated_body || !template_body || !template_section) {
        error = "The selected Word template has no document section setup to copy.";
        return false;
    }

    std::set<std::string> section_ids;
    CollectRelationshipIds(template_section, section_ids);
    pugi::xml_node rel_root = generated_rels.child("Relationships");
    int next_id = 0;
    std::vector<pugi::xml_node> remove_rels;
    for (const pugi::xml_node relation : rel_root.children("Relationship")) {
        const char* id_text = relation.attribute("Id").value();
        int id_number = 0;
        if (std::sscanf(id_text, "rId%d", &id_number) == 1)
            next_id = std::max(next_id, id_number);
        const std::string type = relation.attribute("Type").value();
        if (EndsWith(type, "/header") || EndsWith(type, "/footer") ||
            EndsWith(type, "/settings") || EndsWith(type, "/fontTable") ||
            EndsWith(type, "/theme") || EndsWith(type, "/webSettings") ||
            EndsWith(type, "/footnotes") || EndsWith(type, "/endnotes"))
            remove_rels.push_back(relation);
    }
    for (const pugi::xml_node relation : remove_rels)
        rel_root.remove_child(relation);

    std::map<std::string, std::string> id_map;
    std::set<std::string> copied_parts;
    const Parts generated_source = generated;
    Parts output = std::move(generated);
    for (const pugi::xml_node relation :
         template_rels.child("Relationships").children("Relationship")) {
        const std::string old_id = relation.attribute("Id").value();
        const std::string type = relation.attribute("Type").value();
        if (!IsStyleDependency(type, old_id, section_ids)) continue;
        if (relation.attribute("TargetMode") &&
            std::string(relation.attribute("TargetMode").value()) == "External")
            continue;
        const std::string target = ResolvePart(
            "word/document.xml", relation.attribute("Target").value());
        if (!CopyPartAndDependencies(template_parts, output, target,
                                     copied_parts, error))
            return false;
        const std::string new_id = "rId" + std::to_string(++next_id);
        pugi::xml_node added = rel_root.append_copy(relation);
        added.attribute("Id") = new_id.c_str();
        id_map[old_id] = new_id;
    }

    if (!MergeNumbering(template_parts, generated_source, output,
                        generated_document, generated_styles, copied_parts,
                        error))
        return false;

    if (generated_body.remove_child("w:sectPr")) {
        // The old generated section is intentionally replaced, including an
        // exporter-created page-number footer.
    }
    pugi::xml_node section = generated_body.append_copy(template_section);
    ReplaceRelationshipIds(section, id_map);

    AppendStyleFallbacks(template_styles, generated_styles);
    output["word/document.xml"] = SaveXml(generated_document);
    output["word/_rels/document.xml.rels"] = SaveXml(generated_rels);
    output["word/styles.xml"] = SaveXml(template_styles);
    if (!NumberingReferencesResolve(generated_document, template_styles,
                                    output, error))
        return false;

    for (const auto& copied : copied_parts)
        MergeContentTypeForPart(generated_types, template_types, copied);
    output["[Content_Types].xml"] = SaveXml(generated_types);

    if (!WriteParts(output, out_bytes, error)) {
        out_bytes.clear();
        return false;
    }
    return true;
}

}  // namespace office
