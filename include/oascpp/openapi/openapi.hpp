/**
 * @file openapi.hpp
 * @brief Umbrella header for the OpenAPI 3.0 / 3.1 / 3.2 semantic model and document API.
 *
 * Reading guide / typical flow:
 * - parse a description with an adapter into ParsedDocument;
 * - Document::compile() to build the AST and its shared schema graph;
 * - inspect info(), paths(), operations() or the find_* lookups;
 * - resolve a Target via schema_target() or operation()->request_body() /
 *   response() / request_item() / response_item(), then validate() / decode<T>();
 * - use source_view() on an AST object's DocumentRef for fields not promoted
 *   into the AST, including x- extensions.
 */

#pragma once

#include <oascpp/openapi/document.hpp>
#include <oascpp/openapi/model.hpp>
#include <oascpp/openapi/target.hpp>
