// hf_ext_api.h — the Godot entry points this extension uses, resolved once.
//
// GDExtension hands the library a single resolver (`get_proc_address`) and
// nothing else. Rather than sprinkle lookups through the code, every function
// is declared here as one field of a struct and fetched in one pass at load.
// A typo in a name then fails loudly at startup instead of at the first call.
#ifndef HF_EXT_API_H
#define HF_EXT_API_H

#include "gdextension_interface.h"

// name as Godot spells it, and the suffix of its typedef
// (GDExtensionInterface<Suffix>). Keep this list to what is actually used:
// every entry is a lookup that can fail.
#define HF_EXT_API_LIST(X)                                                                                             \
  X(mem_alloc2, MemAlloc2)                                                                                             \
  X(mem_free, MemFree)                                                                                                 \
  X(print_error, PrintError)                                                                                           \
  X(print_warning, PrintWarning)                                                                                       \
  X(get_godot_version2, GetGodotVersion2)                                                                              \
  X(string_new_with_utf8_chars, StringNewWithUtf8Chars)                                                               \
  X(string_to_utf8_chars, StringToUtf8Chars)                                                                           \
  X(string_name_new_with_latin1_chars, StringNameNewWithLatin1Chars)                                                   \
  X(classdb_construct_object, ClassdbConstructObject)                                                                  \
  X(classdb_register_extension_class6, ClassdbRegisterExtensionClass6)                                                 \
  X(classdb_register_extension_class_method, ClassdbRegisterExtensionClassMethod)                                      \
  X(classdb_unregister_extension_class, ClassdbUnregisterExtensionClass)                                               \
  X(object_set_instance, ObjectSetInstance)                                                                            \
  X(get_variant_from_type_constructor, GetVariantFromTypeConstructor)                                                  \
  X(get_variant_to_type_constructor, GetVariantToTypeConstructor)                                                      \
  X(variant_get_ptr_destructor, VariantGetPtrDestructor)                                                               \
  X(variant_get_ptr_internal_getter, VariantGetPtrInternalGetter)                                                      \
  X(packed_byte_array_operator_index, PackedByteArrayOperatorIndex)                                                    \
  X(packed_int32_array_operator_index, PackedInt32ArrayOperatorIndex)                                                  \
  X(packed_float32_array_operator_index, PackedFloat32ArrayOperatorIndex)

// The GDExtensionInterfaceXxx typedefs are already function *pointer* types,
// so each field is one of those directly. Writing `GDExtensionInterfaceXxx *`
// would declare a pointer to a pointer, which compiles and then refuses to be
// called.
typedef struct {
#define HF_EXT_API_DECL(name, suffix) GDExtensionInterface##suffix name;
  HF_EXT_API_LIST(HF_EXT_API_DECL)
#undef HF_EXT_API_DECL
} hf_ext_api;

// The one instance. A global rather than a parameter because there is exactly
// one Godot, and threading it through every call site would add noise without
// adding a single thing that could vary.
extern hf_ext_api hf_api;

// Resolves every entry in HF_EXT_API_LIST. Returns false, naming the first
// missing function, if the runtime does not offer it — which is the honest
// failure when the library was built against a newer Godot than it is loaded
// into.
bool hf_ext_api_load(GDExtensionInterfaceGetProcAddress get_proc_address);

#endif // HF_EXT_API_H
