// input_mapper_ini.h -- saves and loads an InputMapper through iniFile.
// The only file of the mapper that includes iniFile.h.
//
// Copyright Tim Cottrill. MIT License (see LICENSE).
#pragma once

#include "input_mapper.h"

// Merge-loads [section]: actions present in the file replace their bindings,
// everything else keeps its defaults. A section with the old action_count
// layout (and no "version" key) is imported with the legacy rules. Returns
// false if the section does not exist (nothing changed). The mapper's
// GetLoadReport() says how many lists were replaced and how many tokens were
// skipped as malformed.
bool InputMapperLoadIni(InputMapper& mapper, const char* section = "input");

// Writes the whole mapper in one batch (one file write). Returns false if the
// write failed.
bool InputMapperSaveIni(const InputMapper& mapper, const char* section = "input");
