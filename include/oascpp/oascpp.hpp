/**
 * @file oascpp.hpp
 * @brief Umbrella header for the core layer and the compiled OpenAPI document API.
 *
 * Includes the value model, JSON Pointer helpers, error contract, Result and
 * openapi::Document. JSON adapters are opt-in and live in <oascpp/adapters/...>;
 * programs that only need the value model should include <oascpp/value.hpp> directly.
 *
 * Layer order: value/document_builder -> schema compiler/validator ->
 * openapi::Document -> runtime or static bindings. Each layer borrows views
 * from the one below it, so source documents outlive all compiled artifacts.
 */

#pragma once

#include <oascpp/document_builder.hpp>
#include <oascpp/error.hpp>
#include <oascpp/json_pointer.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <oascpp/version.hpp>
