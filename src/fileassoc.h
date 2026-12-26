#pragma once

// File association: register supported file kinds so Explorer shows the
// MarkDownIt document icon and double-click opens the file in MarkDownIt.
// Registration is per-user (HKCU), no admin rights needed.

enum class FileAssociationKind { Markdown, Svg, Mermaid, Json, Csv };

// Register one file kind for the current user. Markdown also covers the
// conventional .markdown spelling; Mermaid covers .mmd and .mermaid.
// exePath is the full path to MarkDownIt.exe.
void RegisterFileAssociation(const wchar_t* exePath,
                             FileAssociationKind kind);

// Check whether .md files are currently registered to MarkDownIt.
bool IsMdRegistered();
