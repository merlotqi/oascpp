/**
 * @file openapi.hpp
 * @brief Umbrella header for the OpenAPI 3.0 / 3.1 / 3.2 semantic model and document API.
 *
 * Reading guide / typical flow:
 * - parse a description with an adapter into ParsedDocument;
 * - Document::compile() to build the AST and its shared schema graph;
 * - inspect info(), paths(), operations() or the find_* lookups;
 * - validate_* / decode_* against a component schema, or an operation plus
 *   media type and status code;
 * - use source_view() on an AST object's DocumentRef for fields not promoted
 *   into the AST, including x- extensions.
 */

#pragma once

#include <oascpp/openapi/document.hpp>
#include <oascpp/openapi/model.hpp>
