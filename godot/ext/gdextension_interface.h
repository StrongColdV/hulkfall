/**************************************************************************/
/*  gdextension_interface.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

/* GENERATED FILE -- do not edit by hand.
 * Produced by tools/gen_gdextension_header.py from Godot's
 * core/extension/gdextension_interface.json. Regenerate when moving to a new
 * Godot version; the header must match the runtime that loads the library.
 */

#ifndef __cplusplus
#include <stddef.h>
#include <stdint.h>

typedef uint32_t char32_t;
typedef uint16_t char16_t;
#else
#include <cstddef>
#include <cstdint>

extern "C" {
#endif

/* GDExtensionVariantType */
typedef enum {
	GDEXTENSION_VARIANT_TYPE_NIL = 0,
	GDEXTENSION_VARIANT_TYPE_BOOL = 1,
	GDEXTENSION_VARIANT_TYPE_INT = 2,
	GDEXTENSION_VARIANT_TYPE_FLOAT = 3,
	GDEXTENSION_VARIANT_TYPE_STRING = 4,
	GDEXTENSION_VARIANT_TYPE_VECTOR2 = 5,
	GDEXTENSION_VARIANT_TYPE_VECTOR2I = 6,
	GDEXTENSION_VARIANT_TYPE_RECT2 = 7,
	GDEXTENSION_VARIANT_TYPE_RECT2I = 8,
	GDEXTENSION_VARIANT_TYPE_VECTOR3 = 9,
	GDEXTENSION_VARIANT_TYPE_VECTOR3I = 10,
	GDEXTENSION_VARIANT_TYPE_TRANSFORM2D = 11,
	GDEXTENSION_VARIANT_TYPE_VECTOR4 = 12,
	GDEXTENSION_VARIANT_TYPE_VECTOR4I = 13,
	GDEXTENSION_VARIANT_TYPE_PLANE = 14,
	GDEXTENSION_VARIANT_TYPE_QUATERNION = 15,
	GDEXTENSION_VARIANT_TYPE_AABB = 16,
	GDEXTENSION_VARIANT_TYPE_BASIS = 17,
	GDEXTENSION_VARIANT_TYPE_TRANSFORM3D = 18,
	GDEXTENSION_VARIANT_TYPE_PROJECTION = 19,
	GDEXTENSION_VARIANT_TYPE_COLOR = 20,
	GDEXTENSION_VARIANT_TYPE_STRING_NAME = 21,
	GDEXTENSION_VARIANT_TYPE_NODE_PATH = 22,
	GDEXTENSION_VARIANT_TYPE_RID = 23,
	GDEXTENSION_VARIANT_TYPE_OBJECT = 24,
	GDEXTENSION_VARIANT_TYPE_CALLABLE = 25,
	GDEXTENSION_VARIANT_TYPE_SIGNAL = 26,
	GDEXTENSION_VARIANT_TYPE_DICTIONARY = 27,
	GDEXTENSION_VARIANT_TYPE_ARRAY = 28,
	GDEXTENSION_VARIANT_TYPE_PACKED_BYTE_ARRAY = 29,
	GDEXTENSION_VARIANT_TYPE_PACKED_INT32_ARRAY = 30,
	GDEXTENSION_VARIANT_TYPE_PACKED_INT64_ARRAY = 31,
	GDEXTENSION_VARIANT_TYPE_PACKED_FLOAT32_ARRAY = 32,
	GDEXTENSION_VARIANT_TYPE_PACKED_FLOAT64_ARRAY = 33,
	GDEXTENSION_VARIANT_TYPE_PACKED_STRING_ARRAY = 34,
	GDEXTENSION_VARIANT_TYPE_PACKED_VECTOR2_ARRAY = 35,
	GDEXTENSION_VARIANT_TYPE_PACKED_VECTOR3_ARRAY = 36,
	GDEXTENSION_VARIANT_TYPE_PACKED_COLOR_ARRAY = 37,
	GDEXTENSION_VARIANT_TYPE_PACKED_VECTOR4_ARRAY = 38,
	GDEXTENSION_VARIANT_TYPE_VARIANT_MAX = 39,
} GDExtensionVariantType;

/* GDExtensionVariantOperator */
typedef enum {
	GDEXTENSION_VARIANT_OP_EQUAL = 0,
	GDEXTENSION_VARIANT_OP_NOT_EQUAL = 1,
	GDEXTENSION_VARIANT_OP_LESS = 2,
	GDEXTENSION_VARIANT_OP_LESS_EQUAL = 3,
	GDEXTENSION_VARIANT_OP_GREATER = 4,
	GDEXTENSION_VARIANT_OP_GREATER_EQUAL = 5,
	GDEXTENSION_VARIANT_OP_ADD = 6,
	GDEXTENSION_VARIANT_OP_SUBTRACT = 7,
	GDEXTENSION_VARIANT_OP_MULTIPLY = 8,
	GDEXTENSION_VARIANT_OP_DIVIDE = 9,
	GDEXTENSION_VARIANT_OP_NEGATE = 10,
	GDEXTENSION_VARIANT_OP_POSITIVE = 11,
	GDEXTENSION_VARIANT_OP_MODULE = 12,
	GDEXTENSION_VARIANT_OP_POWER = 13,
	GDEXTENSION_VARIANT_OP_SHIFT_LEFT = 14,
	GDEXTENSION_VARIANT_OP_SHIFT_RIGHT = 15,
	GDEXTENSION_VARIANT_OP_BIT_AND = 16,
	GDEXTENSION_VARIANT_OP_BIT_OR = 17,
	GDEXTENSION_VARIANT_OP_BIT_XOR = 18,
	GDEXTENSION_VARIANT_OP_BIT_NEGATE = 19,
	GDEXTENSION_VARIANT_OP_AND = 20,
	GDEXTENSION_VARIANT_OP_OR = 21,
	GDEXTENSION_VARIANT_OP_XOR = 22,
	GDEXTENSION_VARIANT_OP_NOT = 23,
	GDEXTENSION_VARIANT_OP_IN = 24,
	GDEXTENSION_VARIANT_OP_MAX = 25,
} GDExtensionVariantOperator;

/* GDExtensionVariantPtr */
typedef void *GDExtensionVariantPtr;

/* GDExtensionConstVariantPtr */
typedef const void *GDExtensionConstVariantPtr;

/* GDExtensionUninitializedVariantPtr */
typedef void *GDExtensionUninitializedVariantPtr;

/* GDExtensionStringNamePtr */
typedef void *GDExtensionStringNamePtr;

/* GDExtensionConstStringNamePtr */
typedef const void *GDExtensionConstStringNamePtr;

/* GDExtensionUninitializedStringNamePtr */
typedef void *GDExtensionUninitializedStringNamePtr;

/* GDExtensionStringPtr */
typedef void *GDExtensionStringPtr;

/* GDExtensionConstStringPtr */
typedef const void *GDExtensionConstStringPtr;

/* GDExtensionUninitializedStringPtr */
typedef void *GDExtensionUninitializedStringPtr;

/* GDExtensionObjectPtr */
typedef void *GDExtensionObjectPtr;

/* GDExtensionConstObjectPtr */
typedef const void *GDExtensionConstObjectPtr;

/* GDExtensionUninitializedObjectPtr */
typedef void *GDExtensionUninitializedObjectPtr;

/* GDExtensionTypePtr */
typedef void *GDExtensionTypePtr;

/* GDExtensionConstTypePtr */
typedef const void *GDExtensionConstTypePtr;

/* GDExtensionUninitializedTypePtr */
typedef void *GDExtensionUninitializedTypePtr;

/* GDExtensionMethodBindPtr */
typedef const void *GDExtensionMethodBindPtr;

/* GDExtensionInt */
typedef int64_t GDExtensionInt;

/* GDExtensionBool */
typedef uint8_t GDExtensionBool;

/* GDObjectInstanceID */
typedef uint64_t GDObjectInstanceID;

/* GDExtensionRefPtr */
typedef void *GDExtensionRefPtr;

/* GDExtensionConstRefPtr */
typedef const void *GDExtensionConstRefPtr;

/* GDExtensionCallErrorType */
typedef enum {
	GDEXTENSION_CALL_OK = 0,
	GDEXTENSION_CALL_ERROR_INVALID_METHOD = 1,
	GDEXTENSION_CALL_ERROR_INVALID_ARGUMENT = 2,
	GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS = 3,
	GDEXTENSION_CALL_ERROR_TOO_FEW_ARGUMENTS = 4,
	GDEXTENSION_CALL_ERROR_INSTANCE_IS_NULL = 5,
	GDEXTENSION_CALL_ERROR_METHOD_NOT_CONST = 6,
} GDExtensionCallErrorType;

/* GDExtensionCallError */
typedef struct {
	GDExtensionCallErrorType error;
	int32_t argument;
	int32_t expected;
} GDExtensionCallError;

/* GDExtensionVariantFromTypeConstructorFunc */
typedef void (*GDExtensionVariantFromTypeConstructorFunc)(GDExtensionUninitializedVariantPtr, GDExtensionTypePtr);

/* GDExtensionTypeFromVariantConstructorFunc */
typedef void (*GDExtensionTypeFromVariantConstructorFunc)(GDExtensionUninitializedTypePtr, GDExtensionVariantPtr);

/* GDExtensionVariantGetInternalPtrFunc */
typedef void* (*GDExtensionVariantGetInternalPtrFunc)(GDExtensionVariantPtr);

/* GDExtensionPtrOperatorEvaluator */
typedef void (*GDExtensionPtrOperatorEvaluator)(GDExtensionConstTypePtr, GDExtensionConstTypePtr, GDExtensionTypePtr);

/* GDExtensionPtrBuiltInMethod */
typedef void (*GDExtensionPtrBuiltInMethod)(GDExtensionTypePtr, const GDExtensionConstTypePtr*, GDExtensionTypePtr, int32_t);

/* GDExtensionPtrConstructor */
typedef void (*GDExtensionPtrConstructor)(GDExtensionUninitializedTypePtr, const GDExtensionConstTypePtr*);

/* GDExtensionPtrDestructor */
typedef void (*GDExtensionPtrDestructor)(GDExtensionTypePtr);

/* GDExtensionPtrSetter */
typedef void (*GDExtensionPtrSetter)(GDExtensionTypePtr, GDExtensionConstTypePtr);

/* GDExtensionPtrGetter */
typedef void (*GDExtensionPtrGetter)(GDExtensionConstTypePtr, GDExtensionTypePtr);

/* GDExtensionPtrIndexedSetter */
typedef void (*GDExtensionPtrIndexedSetter)(GDExtensionTypePtr, GDExtensionInt, GDExtensionConstTypePtr);

/* GDExtensionPtrIndexedGetter */
typedef void (*GDExtensionPtrIndexedGetter)(GDExtensionConstTypePtr, GDExtensionInt, GDExtensionTypePtr);

/* GDExtensionPtrKeyedSetter */
typedef void (*GDExtensionPtrKeyedSetter)(GDExtensionTypePtr, GDExtensionConstTypePtr, GDExtensionConstTypePtr);

/* GDExtensionPtrKeyedGetter */
typedef void (*GDExtensionPtrKeyedGetter)(GDExtensionConstTypePtr, GDExtensionConstTypePtr, GDExtensionTypePtr);

/* GDExtensionPtrKeyedChecker */
typedef uint32_t (*GDExtensionPtrKeyedChecker)(GDExtensionConstVariantPtr, GDExtensionConstVariantPtr);

/* GDExtensionPtrUtilityFunction */
typedef void (*GDExtensionPtrUtilityFunction)(GDExtensionTypePtr, const GDExtensionConstTypePtr*, int32_t);

/* GDExtensionClassConstructor */
typedef GDExtensionObjectPtr (*GDExtensionClassConstructor)(void);

/* GDExtensionInstanceBindingCreateCallback */
typedef void* (*GDExtensionInstanceBindingCreateCallback)(void*, void*);

/* GDExtensionInstanceBindingFreeCallback */
typedef void (*GDExtensionInstanceBindingFreeCallback)(void*, void*, void*);

/* GDExtensionInstanceBindingReferenceCallback */
typedef GDExtensionBool (*GDExtensionInstanceBindingReferenceCallback)(void*, void*, GDExtensionBool);

/* GDExtensionInstanceBindingCallbacks */
typedef struct {
	GDExtensionInstanceBindingCreateCallback create_callback;
	GDExtensionInstanceBindingFreeCallback free_callback;
	GDExtensionInstanceBindingReferenceCallback reference_callback;
} GDExtensionInstanceBindingCallbacks;

/* GDExtensionClassInstancePtr */
typedef void *GDExtensionClassInstancePtr;

/* GDExtensionClassSet */
typedef GDExtensionBool (*GDExtensionClassSet)(GDExtensionClassInstancePtr, GDExtensionConstStringNamePtr, GDExtensionConstVariantPtr);

/* GDExtensionClassGet */
typedef GDExtensionBool (*GDExtensionClassGet)(GDExtensionClassInstancePtr, GDExtensionConstStringNamePtr, GDExtensionVariantPtr);

/* GDExtensionClassGetRID */
typedef uint64_t (*GDExtensionClassGetRID)(GDExtensionClassInstancePtr);

/* GDExtensionPropertyInfo */
typedef struct {
	GDExtensionVariantType type;
	GDExtensionStringNamePtr name;
	GDExtensionStringNamePtr class_name;
	uint32_t hint;
	GDExtensionStringPtr hint_string;
	uint32_t usage;
} GDExtensionPropertyInfo;

/* GDExtensionMethodInfo */
typedef struct {
	GDExtensionStringNamePtr name;
	GDExtensionPropertyInfo return_value;
	uint32_t flags;
	int32_t id;
	uint32_t argument_count;
	GDExtensionPropertyInfo* arguments;
	uint32_t default_argument_count;
	GDExtensionVariantPtr* default_arguments;
} GDExtensionMethodInfo;

/* GDExtensionClassGetPropertyList */
typedef const GDExtensionPropertyInfo* (*GDExtensionClassGetPropertyList)(GDExtensionClassInstancePtr, uint32_t*);

/* GDExtensionClassFreePropertyList */
typedef void (*GDExtensionClassFreePropertyList)(GDExtensionClassInstancePtr, const GDExtensionPropertyInfo*);

/* GDExtensionClassFreePropertyList2 */
typedef void (*GDExtensionClassFreePropertyList2)(GDExtensionClassInstancePtr, const GDExtensionPropertyInfo*, uint32_t);

/* GDExtensionClassPropertyCanRevert */
typedef GDExtensionBool (*GDExtensionClassPropertyCanRevert)(GDExtensionClassInstancePtr, GDExtensionConstStringNamePtr);

/* GDExtensionClassPropertyGetRevert */
typedef GDExtensionBool (*GDExtensionClassPropertyGetRevert)(GDExtensionClassInstancePtr, GDExtensionConstStringNamePtr, GDExtensionVariantPtr);

/* GDExtensionClassValidateProperty */
typedef GDExtensionBool (*GDExtensionClassValidateProperty)(GDExtensionClassInstancePtr, GDExtensionPropertyInfo*);

/* GDExtensionClassNotification */
typedef void (*GDExtensionClassNotification)(GDExtensionClassInstancePtr, int32_t);

/* GDExtensionClassNotification2 */
typedef void (*GDExtensionClassNotification2)(GDExtensionClassInstancePtr, int32_t, GDExtensionBool);

/* GDExtensionClassToString */
typedef void (*GDExtensionClassToString)(GDExtensionClassInstancePtr, GDExtensionBool*, GDExtensionStringPtr);

/* GDExtensionClassReference */
typedef void (*GDExtensionClassReference)(GDExtensionClassInstancePtr);

/* GDExtensionClassUnreference */
typedef void (*GDExtensionClassUnreference)(GDExtensionClassInstancePtr);

/* GDExtensionClassCallVirtual */
typedef void (*GDExtensionClassCallVirtual)(GDExtensionClassInstancePtr, const GDExtensionConstTypePtr*, GDExtensionTypePtr);

/* GDExtensionClassCreateInstance */
typedef GDExtensionObjectPtr (*GDExtensionClassCreateInstance)(void*);

/* GDExtensionClassCreateInstance2 */
typedef GDExtensionObjectPtr (*GDExtensionClassCreateInstance2)(void*, GDExtensionBool);

/* GDExtensionClassCreateInstance3 */
typedef GDExtensionObjectPtr (*GDExtensionClassCreateInstance3)(void*, GDExtensionBool);

/* GDExtensionClassFreeInstance */
typedef void (*GDExtensionClassFreeInstance)(void*, GDExtensionClassInstancePtr);

/* GDExtensionClassRecreateInstance */
typedef GDExtensionClassInstancePtr (*GDExtensionClassRecreateInstance)(void*, GDExtensionObjectPtr);

/* GDExtensionClassGetVirtual */
typedef GDExtensionClassCallVirtual (*GDExtensionClassGetVirtual)(void*, GDExtensionConstStringNamePtr);

/* GDExtensionClassGetVirtual2 */
typedef GDExtensionClassCallVirtual (*GDExtensionClassGetVirtual2)(void*, GDExtensionConstStringNamePtr, uint32_t);

/* GDExtensionClassGetVirtualCallData */
typedef void* (*GDExtensionClassGetVirtualCallData)(void*, GDExtensionConstStringNamePtr);

/* GDExtensionClassGetVirtualCallData2 */
typedef void* (*GDExtensionClassGetVirtualCallData2)(void*, GDExtensionConstStringNamePtr, uint32_t);

/* GDExtensionClassCallVirtualWithData */
typedef void (*GDExtensionClassCallVirtualWithData)(GDExtensionClassInstancePtr, GDExtensionConstStringNamePtr, void*, const GDExtensionConstTypePtr*, GDExtensionTypePtr);

/* GDExtensionClassCreationInfo */
typedef struct {
	GDExtensionBool is_virtual;
	GDExtensionBool is_abstract;
	GDExtensionClassSet set_func;
	GDExtensionClassGet get_func;
	GDExtensionClassGetPropertyList get_property_list_func;
	GDExtensionClassFreePropertyList free_property_list_func;
	GDExtensionClassPropertyCanRevert property_can_revert_func;
	GDExtensionClassPropertyGetRevert property_get_revert_func;
	GDExtensionClassNotification notification_func;
	GDExtensionClassToString to_string_func;
	GDExtensionClassReference reference_func;
	GDExtensionClassUnreference unreference_func;
	GDExtensionClassCreateInstance create_instance_func;
	GDExtensionClassFreeInstance free_instance_func;
	GDExtensionClassGetVirtual get_virtual_func;
	GDExtensionClassGetRID get_rid_func;
	void* class_userdata;
} GDExtensionClassCreationInfo;

/* GDExtensionClassCreationInfo2 */
typedef struct {
	GDExtensionBool is_virtual;
	GDExtensionBool is_abstract;
	GDExtensionBool is_exposed;
	GDExtensionClassSet set_func;
	GDExtensionClassGet get_func;
	GDExtensionClassGetPropertyList get_property_list_func;
	GDExtensionClassFreePropertyList free_property_list_func;
	GDExtensionClassPropertyCanRevert property_can_revert_func;
	GDExtensionClassPropertyGetRevert property_get_revert_func;
	GDExtensionClassValidateProperty validate_property_func;
	GDExtensionClassNotification2 notification_func;
	GDExtensionClassToString to_string_func;
	GDExtensionClassReference reference_func;
	GDExtensionClassUnreference unreference_func;
	GDExtensionClassCreateInstance create_instance_func;
	GDExtensionClassFreeInstance free_instance_func;
	GDExtensionClassRecreateInstance recreate_instance_func;
	GDExtensionClassGetVirtual get_virtual_func;
	GDExtensionClassGetVirtualCallData get_virtual_call_data_func;
	GDExtensionClassCallVirtualWithData call_virtual_with_data_func;
	GDExtensionClassGetRID get_rid_func;
	void* class_userdata;
} GDExtensionClassCreationInfo2;

/* GDExtensionClassCreationInfo3 */
typedef struct {
	GDExtensionBool is_virtual;
	GDExtensionBool is_abstract;
	GDExtensionBool is_exposed;
	GDExtensionBool is_runtime;
	GDExtensionClassSet set_func;
	GDExtensionClassGet get_func;
	GDExtensionClassGetPropertyList get_property_list_func;
	GDExtensionClassFreePropertyList2 free_property_list_func;
	GDExtensionClassPropertyCanRevert property_can_revert_func;
	GDExtensionClassPropertyGetRevert property_get_revert_func;
	GDExtensionClassValidateProperty validate_property_func;
	GDExtensionClassNotification2 notification_func;
	GDExtensionClassToString to_string_func;
	GDExtensionClassReference reference_func;
	GDExtensionClassUnreference unreference_func;
	GDExtensionClassCreateInstance create_instance_func;
	GDExtensionClassFreeInstance free_instance_func;
	GDExtensionClassRecreateInstance recreate_instance_func;
	GDExtensionClassGetVirtual get_virtual_func;
	GDExtensionClassGetVirtualCallData get_virtual_call_data_func;
	GDExtensionClassCallVirtualWithData call_virtual_with_data_func;
	GDExtensionClassGetRID get_rid_func;
	void* class_userdata;
} GDExtensionClassCreationInfo3;

/* GDExtensionClassCreationInfo4 */
typedef struct {
	GDExtensionBool is_virtual;
	GDExtensionBool is_abstract;
	GDExtensionBool is_exposed;
	GDExtensionBool is_runtime;
	GDExtensionConstStringPtr icon_path;
	GDExtensionClassSet set_func;
	GDExtensionClassGet get_func;
	GDExtensionClassGetPropertyList get_property_list_func;
	GDExtensionClassFreePropertyList2 free_property_list_func;
	GDExtensionClassPropertyCanRevert property_can_revert_func;
	GDExtensionClassPropertyGetRevert property_get_revert_func;
	GDExtensionClassValidateProperty validate_property_func;
	GDExtensionClassNotification2 notification_func;
	GDExtensionClassToString to_string_func;
	GDExtensionClassReference reference_func;
	GDExtensionClassUnreference unreference_func;
	GDExtensionClassCreateInstance2 create_instance_func;
	GDExtensionClassFreeInstance free_instance_func;
	GDExtensionClassRecreateInstance recreate_instance_func;
	GDExtensionClassGetVirtual2 get_virtual_func;
	GDExtensionClassGetVirtualCallData2 get_virtual_call_data_func;
	GDExtensionClassCallVirtualWithData call_virtual_with_data_func;
	void* class_userdata;
} GDExtensionClassCreationInfo4;

/* GDExtensionClassCreationInfo5 */
typedef GDExtensionClassCreationInfo4 GDExtensionClassCreationInfo5;

/* GDExtensionClassCreationInfo6 */
typedef struct {
	GDExtensionBool is_virtual;
	GDExtensionBool is_abstract;
	GDExtensionBool is_exposed;
	GDExtensionBool is_runtime;
	GDExtensionConstStringPtr icon_path;
	GDExtensionClassSet set_func;
	GDExtensionClassGet get_func;
	GDExtensionClassGetPropertyList get_property_list_func;
	GDExtensionClassFreePropertyList2 free_property_list_func;
	GDExtensionClassPropertyCanRevert property_can_revert_func;
	GDExtensionClassPropertyGetRevert property_get_revert_func;
	GDExtensionClassValidateProperty validate_property_func;
	GDExtensionClassNotification2 notification_func;
	GDExtensionClassToString to_string_func;
	GDExtensionClassReference reference_func;
	GDExtensionClassUnreference unreference_func;
	GDExtensionClassCreateInstance3 create_instance_func;
	GDExtensionClassFreeInstance free_instance_func;
	GDExtensionClassRecreateInstance recreate_instance_func;
	GDExtensionClassGetVirtual2 get_virtual_func;
	GDExtensionClassGetVirtualCallData2 get_virtual_call_data_func;
	GDExtensionClassCallVirtualWithData call_virtual_with_data_func;
	void* class_userdata;
} GDExtensionClassCreationInfo6;

/* GDExtensionClassLibraryPtr */
typedef void *GDExtensionClassLibraryPtr;

/* GDExtensionEditorGetClassesUsedCallback */
typedef void (*GDExtensionEditorGetClassesUsedCallback)(GDExtensionTypePtr);

/* GDExtensionClassMethodFlags */
typedef enum {
	GDEXTENSION_METHOD_FLAG_NORMAL = 1,
	GDEXTENSION_METHOD_FLAG_EDITOR = 2,
	GDEXTENSION_METHOD_FLAG_CONST = 4,
	GDEXTENSION_METHOD_FLAG_VIRTUAL = 8,
	GDEXTENSION_METHOD_FLAG_VARARG = 16,
	GDEXTENSION_METHOD_FLAG_STATIC = 32,
	GDEXTENSION_METHOD_FLAG_VIRTUAL_REQUIRED = 128,
	GDEXTENSION_METHOD_FLAGS_DEFAULT = 1,
} GDExtensionClassMethodFlags;

/* GDExtensionClassMethodArgumentMetadata */
typedef enum {
	GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE = 0,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT8 = 1,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT16 = 2,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT32 = 3,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT64 = 4,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_UINT8 = 5,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_UINT16 = 6,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_UINT32 = 7,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_UINT64 = 8,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_REAL_IS_FLOAT = 9,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_REAL_IS_DOUBLE = 10,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_CHAR16 = 11,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_CHAR32 = 12,
	GDEXTENSION_METHOD_ARGUMENT_METADATA_OBJECT_IS_REQUIRED = 13,
} GDExtensionClassMethodArgumentMetadata;

/* GDExtensionClassMethodCall */
typedef void (*GDExtensionClassMethodCall)(void*, GDExtensionClassInstancePtr, const GDExtensionConstVariantPtr*, GDExtensionInt, GDExtensionVariantPtr, GDExtensionCallError*);

/* GDExtensionClassMethodValidatedCall */
typedef void (*GDExtensionClassMethodValidatedCall)(void*, GDExtensionClassInstancePtr, const GDExtensionConstVariantPtr*, GDExtensionVariantPtr);

/* GDExtensionClassMethodPtrCall */
typedef void (*GDExtensionClassMethodPtrCall)(void*, GDExtensionClassInstancePtr, const GDExtensionConstTypePtr*, GDExtensionTypePtr);

/* GDExtensionClassMethodInfo */
typedef struct {
	GDExtensionStringNamePtr name;
	void* method_userdata;
	GDExtensionClassMethodCall call_func;
	GDExtensionClassMethodPtrCall ptrcall_func;
	uint32_t method_flags;
	GDExtensionBool has_return_value;
	GDExtensionPropertyInfo* return_value_info;
	GDExtensionClassMethodArgumentMetadata return_value_metadata;
	uint32_t argument_count;
	GDExtensionPropertyInfo* arguments_info;
	GDExtensionClassMethodArgumentMetadata* arguments_metadata;
	uint32_t default_argument_count;
	GDExtensionVariantPtr* default_arguments;
} GDExtensionClassMethodInfo;

/* GDExtensionClassVirtualMethodInfo */
typedef struct {
	GDExtensionStringNamePtr name;
	uint32_t method_flags;
	GDExtensionPropertyInfo return_value;
	GDExtensionClassMethodArgumentMetadata return_value_metadata;
	uint32_t argument_count;
	GDExtensionPropertyInfo* arguments;
	GDExtensionClassMethodArgumentMetadata* arguments_metadata;
} GDExtensionClassVirtualMethodInfo;

/* GDExtensionCallableCustomCall */
typedef void (*GDExtensionCallableCustomCall)(void*, const GDExtensionConstVariantPtr*, GDExtensionInt, GDExtensionVariantPtr, GDExtensionCallError*);

/* GDExtensionCallableCustomIsValid */
typedef GDExtensionBool (*GDExtensionCallableCustomIsValid)(void*);

/* GDExtensionCallableCustomFree */
typedef void (*GDExtensionCallableCustomFree)(void*);

/* GDExtensionCallableCustomHash */
typedef uint32_t (*GDExtensionCallableCustomHash)(void*);

/* GDExtensionCallableCustomEqual */
typedef GDExtensionBool (*GDExtensionCallableCustomEqual)(void*, void*);

/* GDExtensionCallableCustomLessThan */
typedef GDExtensionBool (*GDExtensionCallableCustomLessThan)(void*, void*);

/* GDExtensionCallableCustomToString */
typedef void (*GDExtensionCallableCustomToString)(void*, GDExtensionBool*, GDExtensionStringPtr);

/* GDExtensionCallableCustomGetArgumentCount */
typedef GDExtensionInt (*GDExtensionCallableCustomGetArgumentCount)(void*, GDExtensionBool*);

/* GDExtensionCallableCustomInfo */
typedef struct {
	void* callable_userdata;
	void* token;
	GDObjectInstanceID object_id;
	GDExtensionCallableCustomCall call_func;
	GDExtensionCallableCustomIsValid is_valid_func;
	GDExtensionCallableCustomFree free_func;
	GDExtensionCallableCustomHash hash_func;
	GDExtensionCallableCustomEqual equal_func;
	GDExtensionCallableCustomLessThan less_than_func;
	GDExtensionCallableCustomToString to_string_func;
} GDExtensionCallableCustomInfo;

/* GDExtensionCallableCustomInfo2 */
typedef struct {
	void* callable_userdata;
	void* token;
	GDObjectInstanceID object_id;
	GDExtensionCallableCustomCall call_func;
	GDExtensionCallableCustomIsValid is_valid_func;
	GDExtensionCallableCustomFree free_func;
	GDExtensionCallableCustomHash hash_func;
	GDExtensionCallableCustomEqual equal_func;
	GDExtensionCallableCustomLessThan less_than_func;
	GDExtensionCallableCustomToString to_string_func;
	GDExtensionCallableCustomGetArgumentCount get_argument_count_func;
} GDExtensionCallableCustomInfo2;

/* GDExtensionScriptInstanceDataPtr */
typedef void *GDExtensionScriptInstanceDataPtr;

/* GDExtensionScriptInstanceSet */
typedef GDExtensionBool (*GDExtensionScriptInstanceSet)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, GDExtensionConstVariantPtr);

/* GDExtensionScriptInstanceGet */
typedef GDExtensionBool (*GDExtensionScriptInstanceGet)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, GDExtensionVariantPtr);

/* GDExtensionScriptInstanceGetPropertyList */
typedef const GDExtensionPropertyInfo* (*GDExtensionScriptInstanceGetPropertyList)(GDExtensionScriptInstanceDataPtr, uint32_t*);

/* GDExtensionScriptInstanceFreePropertyList */
typedef void (*GDExtensionScriptInstanceFreePropertyList)(GDExtensionScriptInstanceDataPtr, const GDExtensionPropertyInfo*);

/* GDExtensionScriptInstanceFreePropertyList2 */
typedef void (*GDExtensionScriptInstanceFreePropertyList2)(GDExtensionScriptInstanceDataPtr, const GDExtensionPropertyInfo*, uint32_t);

/* GDExtensionScriptInstanceGetClassCategory */
typedef GDExtensionBool (*GDExtensionScriptInstanceGetClassCategory)(GDExtensionScriptInstanceDataPtr, GDExtensionPropertyInfo*);

/* GDExtensionScriptInstanceGetPropertyType */
typedef GDExtensionVariantType (*GDExtensionScriptInstanceGetPropertyType)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, GDExtensionBool*);

/* GDExtensionScriptInstanceValidateProperty */
typedef GDExtensionBool (*GDExtensionScriptInstanceValidateProperty)(GDExtensionScriptInstanceDataPtr, GDExtensionPropertyInfo*);

/* GDExtensionScriptInstancePropertyCanRevert */
typedef GDExtensionBool (*GDExtensionScriptInstancePropertyCanRevert)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr);

/* GDExtensionScriptInstancePropertyGetRevert */
typedef GDExtensionBool (*GDExtensionScriptInstancePropertyGetRevert)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, GDExtensionVariantPtr);

/* GDExtensionScriptInstanceGetOwner */
typedef GDExtensionObjectPtr (*GDExtensionScriptInstanceGetOwner)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstancePropertyStateAdd */
typedef void (*GDExtensionScriptInstancePropertyStateAdd)(GDExtensionConstStringNamePtr, GDExtensionConstVariantPtr, void*);

/* GDExtensionScriptInstanceGetPropertyState */
typedef void (*GDExtensionScriptInstanceGetPropertyState)(GDExtensionScriptInstanceDataPtr, GDExtensionScriptInstancePropertyStateAdd, void*);

/* GDExtensionScriptInstanceGetMethodList */
typedef const GDExtensionMethodInfo* (*GDExtensionScriptInstanceGetMethodList)(GDExtensionScriptInstanceDataPtr, uint32_t*);

/* GDExtensionScriptInstanceFreeMethodList */
typedef void (*GDExtensionScriptInstanceFreeMethodList)(GDExtensionScriptInstanceDataPtr, const GDExtensionMethodInfo*);

/* GDExtensionScriptInstanceFreeMethodList2 */
typedef void (*GDExtensionScriptInstanceFreeMethodList2)(GDExtensionScriptInstanceDataPtr, const GDExtensionMethodInfo*, uint32_t);

/* GDExtensionScriptInstanceHasMethod */
typedef GDExtensionBool (*GDExtensionScriptInstanceHasMethod)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr);

/* GDExtensionScriptInstanceGetMethodArgumentCount */
typedef GDExtensionInt (*GDExtensionScriptInstanceGetMethodArgumentCount)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, GDExtensionBool*);

/* GDExtensionScriptInstanceCall */
typedef void (*GDExtensionScriptInstanceCall)(GDExtensionScriptInstanceDataPtr, GDExtensionConstStringNamePtr, const GDExtensionConstVariantPtr*, GDExtensionInt, GDExtensionVariantPtr, GDExtensionCallError*);

/* GDExtensionScriptInstanceNotification */
typedef void (*GDExtensionScriptInstanceNotification)(GDExtensionScriptInstanceDataPtr, int32_t);

/* GDExtensionScriptInstanceNotification2 */
typedef void (*GDExtensionScriptInstanceNotification2)(GDExtensionScriptInstanceDataPtr, int32_t, GDExtensionBool);

/* GDExtensionScriptInstanceToString */
typedef void (*GDExtensionScriptInstanceToString)(GDExtensionScriptInstanceDataPtr, GDExtensionBool*, GDExtensionStringPtr);

/* GDExtensionScriptInstanceRefCountIncremented */
typedef void (*GDExtensionScriptInstanceRefCountIncremented)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstanceRefCountDecremented */
typedef GDExtensionBool (*GDExtensionScriptInstanceRefCountDecremented)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstanceGetScript */
typedef GDExtensionObjectPtr (*GDExtensionScriptInstanceGetScript)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstanceIsPlaceholder */
typedef GDExtensionBool (*GDExtensionScriptInstanceIsPlaceholder)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptLanguagePtr */
typedef void *GDExtensionScriptLanguagePtr;

/* GDExtensionScriptInstanceGetLanguage */
typedef GDExtensionScriptLanguagePtr (*GDExtensionScriptInstanceGetLanguage)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstanceFree */
typedef void (*GDExtensionScriptInstanceFree)(GDExtensionScriptInstanceDataPtr);

/* GDExtensionScriptInstancePtr */
typedef void *GDExtensionScriptInstancePtr;

/* GDExtensionScriptInstanceInfo */
typedef struct {
	GDExtensionScriptInstanceSet set_func;
	GDExtensionScriptInstanceGet get_func;
	GDExtensionScriptInstanceGetPropertyList get_property_list_func;
	GDExtensionScriptInstanceFreePropertyList free_property_list_func;
	GDExtensionScriptInstancePropertyCanRevert property_can_revert_func;
	GDExtensionScriptInstancePropertyGetRevert property_get_revert_func;
	GDExtensionScriptInstanceGetOwner get_owner_func;
	GDExtensionScriptInstanceGetPropertyState get_property_state_func;
	GDExtensionScriptInstanceGetMethodList get_method_list_func;
	GDExtensionScriptInstanceFreeMethodList free_method_list_func;
	GDExtensionScriptInstanceGetPropertyType get_property_type_func;
	GDExtensionScriptInstanceHasMethod has_method_func;
	GDExtensionScriptInstanceCall call_func;
	GDExtensionScriptInstanceNotification notification_func;
	GDExtensionScriptInstanceToString to_string_func;
	GDExtensionScriptInstanceRefCountIncremented refcount_incremented_func;
	GDExtensionScriptInstanceRefCountDecremented refcount_decremented_func;
	GDExtensionScriptInstanceGetScript get_script_func;
	GDExtensionScriptInstanceIsPlaceholder is_placeholder_func;
	GDExtensionScriptInstanceSet set_fallback_func;
	GDExtensionScriptInstanceGet get_fallback_func;
	GDExtensionScriptInstanceGetLanguage get_language_func;
	GDExtensionScriptInstanceFree free_func;
} GDExtensionScriptInstanceInfo;

/* GDExtensionScriptInstanceInfo2 */
typedef struct {
	GDExtensionScriptInstanceSet set_func;
	GDExtensionScriptInstanceGet get_func;
	GDExtensionScriptInstanceGetPropertyList get_property_list_func;
	GDExtensionScriptInstanceFreePropertyList free_property_list_func;
	GDExtensionScriptInstanceGetClassCategory get_class_category_func;
	GDExtensionScriptInstancePropertyCanRevert property_can_revert_func;
	GDExtensionScriptInstancePropertyGetRevert property_get_revert_func;
	GDExtensionScriptInstanceGetOwner get_owner_func;
	GDExtensionScriptInstanceGetPropertyState get_property_state_func;
	GDExtensionScriptInstanceGetMethodList get_method_list_func;
	GDExtensionScriptInstanceFreeMethodList free_method_list_func;
	GDExtensionScriptInstanceGetPropertyType get_property_type_func;
	GDExtensionScriptInstanceValidateProperty validate_property_func;
	GDExtensionScriptInstanceHasMethod has_method_func;
	GDExtensionScriptInstanceCall call_func;
	GDExtensionScriptInstanceNotification2 notification_func;
	GDExtensionScriptInstanceToString to_string_func;
	GDExtensionScriptInstanceRefCountIncremented refcount_incremented_func;
	GDExtensionScriptInstanceRefCountDecremented refcount_decremented_func;
	GDExtensionScriptInstanceGetScript get_script_func;
	GDExtensionScriptInstanceIsPlaceholder is_placeholder_func;
	GDExtensionScriptInstanceSet set_fallback_func;
	GDExtensionScriptInstanceGet get_fallback_func;
	GDExtensionScriptInstanceGetLanguage get_language_func;
	GDExtensionScriptInstanceFree free_func;
} GDExtensionScriptInstanceInfo2;

/* GDExtensionScriptInstanceInfo3 */
typedef struct {
	GDExtensionScriptInstanceSet set_func;
	GDExtensionScriptInstanceGet get_func;
	GDExtensionScriptInstanceGetPropertyList get_property_list_func;
	GDExtensionScriptInstanceFreePropertyList2 free_property_list_func;
	GDExtensionScriptInstanceGetClassCategory get_class_category_func;
	GDExtensionScriptInstancePropertyCanRevert property_can_revert_func;
	GDExtensionScriptInstancePropertyGetRevert property_get_revert_func;
	GDExtensionScriptInstanceGetOwner get_owner_func;
	GDExtensionScriptInstanceGetPropertyState get_property_state_func;
	GDExtensionScriptInstanceGetMethodList get_method_list_func;
	GDExtensionScriptInstanceFreeMethodList2 free_method_list_func;
	GDExtensionScriptInstanceGetPropertyType get_property_type_func;
	GDExtensionScriptInstanceValidateProperty validate_property_func;
	GDExtensionScriptInstanceHasMethod has_method_func;
	GDExtensionScriptInstanceGetMethodArgumentCount get_method_argument_count_func;
	GDExtensionScriptInstanceCall call_func;
	GDExtensionScriptInstanceNotification2 notification_func;
	GDExtensionScriptInstanceToString to_string_func;
	GDExtensionScriptInstanceRefCountIncremented refcount_incremented_func;
	GDExtensionScriptInstanceRefCountDecremented refcount_decremented_func;
	GDExtensionScriptInstanceGetScript get_script_func;
	GDExtensionScriptInstanceIsPlaceholder is_placeholder_func;
	GDExtensionScriptInstanceSet set_fallback_func;
	GDExtensionScriptInstanceGet get_fallback_func;
	GDExtensionScriptInstanceGetLanguage get_language_func;
	GDExtensionScriptInstanceFree free_func;
} GDExtensionScriptInstanceInfo3;

/* GDExtensionWorkerThreadPoolGroupTask */
typedef void (*GDExtensionWorkerThreadPoolGroupTask)(void*, uint32_t);

/* GDExtensionWorkerThreadPoolTask */
typedef void (*GDExtensionWorkerThreadPoolTask)(void*);

/* GDExtensionInitializationLevel */
typedef enum {
	GDEXTENSION_INITIALIZATION_CORE = 0,
	GDEXTENSION_INITIALIZATION_SERVERS = 1,
	GDEXTENSION_INITIALIZATION_SCENE = 2,
	GDEXTENSION_INITIALIZATION_EDITOR = 3,
	GDEXTENSION_MAX_INITIALIZATION_LEVEL = 4,
} GDExtensionInitializationLevel;

/* GDExtensionInitializeCallback */
typedef void (*GDExtensionInitializeCallback)(void*, GDExtensionInitializationLevel);

/* GDExtensionDeinitializeCallback */
typedef void (*GDExtensionDeinitializeCallback)(void*, GDExtensionInitializationLevel);

/* GDExtensionInitialization */
typedef struct {
	GDExtensionInitializationLevel minimum_initialization_level;
	void* userdata;
	GDExtensionInitializeCallback initialize;
	GDExtensionDeinitializeCallback deinitialize;
} GDExtensionInitialization;

/* GDExtensionInterfaceFunctionPtr */
typedef void (*GDExtensionInterfaceFunctionPtr)(void);

/* GDExtensionInterfaceGetProcAddress */
typedef GDExtensionInterfaceFunctionPtr (*GDExtensionInterfaceGetProcAddress)(const char*);

/* GDExtensionInitializationFunction */
typedef GDExtensionBool (*GDExtensionInitializationFunction)(GDExtensionInterfaceGetProcAddress, GDExtensionClassLibraryPtr, GDExtensionInitialization*);

/* GDExtensionGodotVersion */
typedef struct {
	uint32_t major;
	uint32_t minor;
	uint32_t patch;
	const char* string;
} GDExtensionGodotVersion;

/* GDExtensionGodotVersion2 */
typedef struct {
	uint32_t major;
	uint32_t minor;
	uint32_t patch;
	uint32_t hex;
	const char* status;
	const char* build;
	const char* hash;
	uint64_t timestamp;
	const char* string;
} GDExtensionGodotVersion2;

/* GDExtensionMainLoopStartupCallback */
typedef void (*GDExtensionMainLoopStartupCallback)(void);

/* GDExtensionMainLoopShutdownCallback */
typedef void (*GDExtensionMainLoopShutdownCallback)(void);

/* GDExtensionMainLoopFrameCallback */
typedef void (*GDExtensionMainLoopFrameCallback)(void);

/* GDExtensionMainLoopCallbacks */
typedef struct {
	GDExtensionMainLoopStartupCallback startup_func;
	GDExtensionMainLoopShutdownCallback shutdown_func;
	GDExtensionMainLoopFrameCallback frame_func;
} GDExtensionMainLoopCallbacks;

/* INTERFACE */
typedef void (*GDExtensionInterfaceGetGodotVersion)(GDExtensionGodotVersion* r_godot_version);
typedef void (*GDExtensionInterfaceGetGodotVersion2)(GDExtensionGodotVersion2* r_godot_version);
typedef void* (*GDExtensionInterfaceMemAlloc)(size_t p_bytes);
typedef void* (*GDExtensionInterfaceMemRealloc)(void* p_ptr, size_t p_bytes);
typedef void (*GDExtensionInterfaceMemFree)(void* p_ptr);
typedef void* (*GDExtensionInterfaceMemAlloc2)(size_t p_bytes, GDExtensionBool p_pad_align);
typedef void* (*GDExtensionInterfaceMemRealloc2)(void* p_ptr, size_t p_bytes, GDExtensionBool p_pad_align);
typedef void (*GDExtensionInterfaceMemFree2)(void* p_ptr, GDExtensionBool p_pad_align);
typedef void (*GDExtensionInterfacePrintError)(const char* p_description, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef void (*GDExtensionInterfacePrintErrorWithMessage)(const char* p_description, const char* p_message, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef void (*GDExtensionInterfacePrintWarning)(const char* p_description, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef void (*GDExtensionInterfacePrintWarningWithMessage)(const char* p_description, const char* p_message, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef void (*GDExtensionInterfacePrintScriptError)(const char* p_description, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef void (*GDExtensionInterfacePrintScriptErrorWithMessage)(const char* p_description, const char* p_message, const char* p_function, const char* p_file, int32_t p_line, GDExtensionBool p_editor_notify);
typedef uint64_t (*GDExtensionInterfaceGetNativeStructSize)(GDExtensionConstStringNamePtr p_name);
typedef void (*GDExtensionInterfaceVariantNewCopy)(GDExtensionUninitializedVariantPtr r_dest, GDExtensionConstVariantPtr p_src);
typedef void (*GDExtensionInterfaceVariantNewNil)(GDExtensionUninitializedVariantPtr r_dest);
typedef void (*GDExtensionInterfaceVariantDestroy)(GDExtensionVariantPtr p_self);
typedef void (*GDExtensionInterfaceVariantCall)(GDExtensionVariantPtr p_self, GDExtensionConstStringNamePtr p_method, const GDExtensionConstVariantPtr* p_args, GDExtensionInt p_argument_count, GDExtensionUninitializedVariantPtr r_return, GDExtensionCallError* r_error);
typedef void (*GDExtensionInterfaceVariantCallStatic)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_method, const GDExtensionConstVariantPtr* p_args, GDExtensionInt p_argument_count, GDExtensionUninitializedVariantPtr r_return, GDExtensionCallError* r_error);
typedef void (*GDExtensionInterfaceVariantEvaluate)(GDExtensionVariantOperator p_op, GDExtensionConstVariantPtr p_a, GDExtensionConstVariantPtr p_b, GDExtensionUninitializedVariantPtr r_return, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantSet)(GDExtensionVariantPtr p_self, GDExtensionConstVariantPtr p_key, GDExtensionConstVariantPtr p_value, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantSetNamed)(GDExtensionVariantPtr p_self, GDExtensionConstStringNamePtr p_key, GDExtensionConstVariantPtr p_value, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantSetKeyed)(GDExtensionVariantPtr p_self, GDExtensionConstVariantPtr p_key, GDExtensionConstVariantPtr p_value, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantSetIndexed)(GDExtensionVariantPtr p_self, GDExtensionInt p_index, GDExtensionConstVariantPtr p_value, GDExtensionBool* r_valid, GDExtensionBool* r_oob);
typedef void (*GDExtensionInterfaceVariantGet)(GDExtensionConstVariantPtr p_self, GDExtensionConstVariantPtr p_key, GDExtensionUninitializedVariantPtr r_ret, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantGetNamed)(GDExtensionConstVariantPtr p_self, GDExtensionConstStringNamePtr p_key, GDExtensionUninitializedVariantPtr r_ret, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantGetKeyed)(GDExtensionConstVariantPtr p_self, GDExtensionConstVariantPtr p_key, GDExtensionUninitializedVariantPtr r_ret, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantGetIndexed)(GDExtensionConstVariantPtr p_self, GDExtensionInt p_index, GDExtensionUninitializedVariantPtr r_ret, GDExtensionBool* r_valid, GDExtensionBool* r_oob);
typedef GDExtensionBool (*GDExtensionInterfaceVariantIterInit)(GDExtensionConstVariantPtr p_self, GDExtensionUninitializedVariantPtr r_iter, GDExtensionBool* r_valid);
typedef GDExtensionBool (*GDExtensionInterfaceVariantIterNext)(GDExtensionConstVariantPtr p_self, GDExtensionVariantPtr r_iter, GDExtensionBool* r_valid);
typedef void (*GDExtensionInterfaceVariantIterGet)(GDExtensionConstVariantPtr p_self, GDExtensionVariantPtr r_iter, GDExtensionUninitializedVariantPtr r_ret, GDExtensionBool* r_valid);
typedef GDExtensionInt (*GDExtensionInterfaceVariantHash)(GDExtensionConstVariantPtr p_self);
typedef GDExtensionInt (*GDExtensionInterfaceVariantRecursiveHash)(GDExtensionConstVariantPtr p_self, GDExtensionInt p_recursion_count);
typedef GDExtensionBool (*GDExtensionInterfaceVariantHashCompare)(GDExtensionConstVariantPtr p_self, GDExtensionConstVariantPtr p_other);
typedef GDExtensionBool (*GDExtensionInterfaceVariantBooleanize)(GDExtensionConstVariantPtr p_self);
typedef void (*GDExtensionInterfaceVariantDuplicate)(GDExtensionConstVariantPtr p_self, GDExtensionVariantPtr r_ret, GDExtensionBool p_deep);
typedef void (*GDExtensionInterfaceVariantStringify)(GDExtensionConstVariantPtr p_self, GDExtensionStringPtr r_ret);
typedef GDExtensionVariantType (*GDExtensionInterfaceVariantGetType)(GDExtensionConstVariantPtr p_self);
typedef GDExtensionBool (*GDExtensionInterfaceVariantHasMethod)(GDExtensionConstVariantPtr p_self, GDExtensionConstStringNamePtr p_method);
typedef GDExtensionBool (*GDExtensionInterfaceVariantHasMember)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_member);
typedef GDExtensionBool (*GDExtensionInterfaceVariantHasKey)(GDExtensionConstVariantPtr p_self, GDExtensionConstVariantPtr p_key, GDExtensionBool* r_valid);
typedef GDObjectInstanceID (*GDExtensionInterfaceVariantGetObjectInstanceId)(GDExtensionConstVariantPtr p_self);
typedef void (*GDExtensionInterfaceVariantGetTypeName)(GDExtensionVariantType p_type, GDExtensionUninitializedStringPtr r_name);
typedef GDExtensionVariantType (*GDExtensionInterfaceVariantGetTypeByName)(GDExtensionConstStringPtr p_type_name);
typedef GDExtensionBool (*GDExtensionInterfaceVariantCanConvert)(GDExtensionVariantType p_from, GDExtensionVariantType p_to);
typedef GDExtensionBool (*GDExtensionInterfaceVariantCanConvertStrict)(GDExtensionVariantType p_from, GDExtensionVariantType p_to);
typedef GDExtensionVariantFromTypeConstructorFunc (*GDExtensionInterfaceGetVariantFromTypeConstructor)(GDExtensionVariantType p_type);
typedef GDExtensionTypeFromVariantConstructorFunc (*GDExtensionInterfaceGetVariantToTypeConstructor)(GDExtensionVariantType p_type);
typedef GDExtensionVariantGetInternalPtrFunc (*GDExtensionInterfaceVariantGetPtrInternalGetter)(GDExtensionVariantType p_type);
typedef GDExtensionPtrOperatorEvaluator (*GDExtensionInterfaceVariantGetPtrOperatorEvaluator)(GDExtensionVariantOperator p_operator, GDExtensionVariantType p_type_a, GDExtensionVariantType p_type_b);
typedef GDExtensionPtrBuiltInMethod (*GDExtensionInterfaceVariantGetPtrBuiltinMethod)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_method, GDExtensionInt p_hash);
typedef GDExtensionPtrConstructor (*GDExtensionInterfaceVariantGetPtrConstructor)(GDExtensionVariantType p_type, int32_t p_constructor);
typedef GDExtensionPtrDestructor (*GDExtensionInterfaceVariantGetPtrDestructor)(GDExtensionVariantType p_type);
typedef void (*GDExtensionInterfaceVariantConstruct)(GDExtensionVariantType p_type, GDExtensionUninitializedVariantPtr r_base, const GDExtensionConstVariantPtr* p_args, int32_t p_argument_count, GDExtensionCallError* r_error);
typedef GDExtensionPtrSetter (*GDExtensionInterfaceVariantGetPtrSetter)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_member);
typedef GDExtensionPtrGetter (*GDExtensionInterfaceVariantGetPtrGetter)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_member);
typedef GDExtensionPtrIndexedSetter (*GDExtensionInterfaceVariantGetPtrIndexedSetter)(GDExtensionVariantType p_type);
typedef GDExtensionPtrIndexedGetter (*GDExtensionInterfaceVariantGetPtrIndexedGetter)(GDExtensionVariantType p_type);
typedef GDExtensionPtrKeyedSetter (*GDExtensionInterfaceVariantGetPtrKeyedSetter)(GDExtensionVariantType p_type);
typedef GDExtensionPtrKeyedGetter (*GDExtensionInterfaceVariantGetPtrKeyedGetter)(GDExtensionVariantType p_type);
typedef GDExtensionPtrKeyedChecker (*GDExtensionInterfaceVariantGetPtrKeyedChecker)(GDExtensionVariantType p_type);
typedef void (*GDExtensionInterfaceVariantGetConstantValue)(GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_constant, GDExtensionUninitializedVariantPtr r_ret);
typedef GDExtensionPtrUtilityFunction (*GDExtensionInterfaceVariantGetPtrUtilityFunction)(GDExtensionConstStringNamePtr p_function, GDExtensionInt p_hash);
typedef void (*GDExtensionInterfaceStringNewWithLatin1Chars)(GDExtensionUninitializedStringPtr r_dest, const char* p_contents);
typedef void (*GDExtensionInterfaceStringNewWithUtf8Chars)(GDExtensionUninitializedStringPtr r_dest, const char* p_contents);
typedef void (*GDExtensionInterfaceStringNewWithUtf16Chars)(GDExtensionUninitializedStringPtr r_dest, const char16_t* p_contents);
typedef void (*GDExtensionInterfaceStringNewWithUtf32Chars)(GDExtensionUninitializedStringPtr r_dest, const char32_t* p_contents);
typedef void (*GDExtensionInterfaceStringNewWithWideChars)(GDExtensionUninitializedStringPtr r_dest, const wchar_t* p_contents);
typedef void (*GDExtensionInterfaceStringNewWithLatin1CharsAndLen)(GDExtensionUninitializedStringPtr r_dest, const char* p_contents, GDExtensionInt p_size);
typedef void (*GDExtensionInterfaceStringNewWithUtf8CharsAndLen)(GDExtensionUninitializedStringPtr r_dest, const char* p_contents, GDExtensionInt p_size);
typedef GDExtensionInt (*GDExtensionInterfaceStringNewWithUtf8CharsAndLen2)(GDExtensionUninitializedStringPtr r_dest, const char* p_contents, GDExtensionInt p_size);
typedef void (*GDExtensionInterfaceStringNewWithUtf16CharsAndLen)(GDExtensionUninitializedStringPtr r_dest, const char16_t* p_contents, GDExtensionInt p_char_count);
typedef GDExtensionInt (*GDExtensionInterfaceStringNewWithUtf16CharsAndLen2)(GDExtensionUninitializedStringPtr r_dest, const char16_t* p_contents, GDExtensionInt p_char_count, GDExtensionBool p_default_little_endian);
typedef void (*GDExtensionInterfaceStringNewWithUtf32CharsAndLen)(GDExtensionUninitializedStringPtr r_dest, const char32_t* p_contents, GDExtensionInt p_char_count);
typedef void (*GDExtensionInterfaceStringNewWithWideCharsAndLen)(GDExtensionUninitializedStringPtr r_dest, const wchar_t* p_contents, GDExtensionInt p_char_count);
typedef GDExtensionInt (*GDExtensionInterfaceStringToLatin1Chars)(GDExtensionConstStringPtr p_self, char* r_text, GDExtensionInt p_max_write_length);
typedef GDExtensionInt (*GDExtensionInterfaceStringToUtf8Chars)(GDExtensionConstStringPtr p_self, char* r_text, GDExtensionInt p_max_write_length);
typedef GDExtensionInt (*GDExtensionInterfaceStringToUtf16Chars)(GDExtensionConstStringPtr p_self, char16_t* r_text, GDExtensionInt p_max_write_length);
typedef GDExtensionInt (*GDExtensionInterfaceStringToUtf32Chars)(GDExtensionConstStringPtr p_self, char32_t* r_text, GDExtensionInt p_max_write_length);
typedef GDExtensionInt (*GDExtensionInterfaceStringToWideChars)(GDExtensionConstStringPtr p_self, wchar_t* r_text, GDExtensionInt p_max_write_length);
typedef char32_t* (*GDExtensionInterfaceStringOperatorIndex)(GDExtensionStringPtr p_self, GDExtensionInt p_index);
typedef const char32_t* (*GDExtensionInterfaceStringOperatorIndexConst)(GDExtensionConstStringPtr p_self, GDExtensionInt p_index);
typedef void (*GDExtensionInterfaceStringOperatorPlusEqString)(GDExtensionStringPtr p_self, GDExtensionConstStringPtr p_b);
typedef void (*GDExtensionInterfaceStringOperatorPlusEqChar)(GDExtensionStringPtr p_self, char32_t p_b);
typedef void (*GDExtensionInterfaceStringOperatorPlusEqCstr)(GDExtensionStringPtr p_self, const char* p_b);
typedef void (*GDExtensionInterfaceStringOperatorPlusEqWcstr)(GDExtensionStringPtr p_self, const wchar_t* p_b);
typedef void (*GDExtensionInterfaceStringOperatorPlusEqC32str)(GDExtensionStringPtr p_self, const char32_t* p_b);
typedef GDExtensionInt (*GDExtensionInterfaceStringResize)(GDExtensionStringPtr p_self, GDExtensionInt p_resize);
typedef void (*GDExtensionInterfaceStringNameNewWithLatin1Chars)(GDExtensionUninitializedStringNamePtr r_dest, const char* p_contents, GDExtensionBool p_is_static);
typedef void (*GDExtensionInterfaceStringNameNewWithUtf8Chars)(GDExtensionUninitializedStringNamePtr r_dest, const char* p_contents);
typedef void (*GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen)(GDExtensionUninitializedStringNamePtr r_dest, const char* p_contents, GDExtensionInt p_size);
typedef GDExtensionInt (*GDExtensionInterfaceXmlParserOpenBuffer)(GDExtensionObjectPtr p_instance, const uint8_t* p_buffer, size_t p_size);
typedef void (*GDExtensionInterfaceFileAccessStoreBuffer)(GDExtensionObjectPtr p_instance, const uint8_t* p_src, uint64_t p_length);
typedef uint64_t (*GDExtensionInterfaceFileAccessGetBuffer)(GDExtensionConstObjectPtr p_instance, uint8_t* p_dst, uint64_t p_length);
typedef uint8_t* (*GDExtensionInterfaceImagePtrw)(GDExtensionObjectPtr p_instance);
typedef const uint8_t* (*GDExtensionInterfaceImagePtr)(GDExtensionObjectPtr p_instance);
typedef int64_t (*GDExtensionInterfaceWorkerThreadPoolAddNativeGroupTask)(GDExtensionObjectPtr p_instance, GDExtensionWorkerThreadPoolGroupTask p_func, void* p_userdata, int32_t p_elements, int32_t p_tasks, GDExtensionBool p_high_priority, GDExtensionConstStringPtr p_description);
typedef int64_t (*GDExtensionInterfaceWorkerThreadPoolAddNativeTask)(GDExtensionObjectPtr p_instance, GDExtensionWorkerThreadPoolTask p_func, void* p_userdata, GDExtensionBool p_high_priority, GDExtensionConstStringPtr p_description);
typedef uint8_t* (*GDExtensionInterfacePackedByteArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef const uint8_t* (*GDExtensionInterfacePackedByteArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef float* (*GDExtensionInterfacePackedFloat32ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef const float* (*GDExtensionInterfacePackedFloat32ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef double* (*GDExtensionInterfacePackedFloat64ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef const double* (*GDExtensionInterfacePackedFloat64ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef int32_t* (*GDExtensionInterfacePackedInt32ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef const int32_t* (*GDExtensionInterfacePackedInt32ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef int64_t* (*GDExtensionInterfacePackedInt64ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef const int64_t* (*GDExtensionInterfacePackedInt64ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionStringPtr (*GDExtensionInterfacePackedStringArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionStringPtr (*GDExtensionInterfacePackedStringArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector2ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector2ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector3ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector3ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector4ArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedVector4ArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedColorArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionTypePtr (*GDExtensionInterfacePackedColorArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionVariantPtr (*GDExtensionInterfaceArrayOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionInt p_index);
typedef GDExtensionVariantPtr (*GDExtensionInterfaceArrayOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionInt p_index);
typedef void (*GDExtensionInterfaceArrayRef)(GDExtensionTypePtr p_self, GDExtensionConstTypePtr p_from);
typedef void (*GDExtensionInterfaceArraySetTyped)(GDExtensionTypePtr p_self, GDExtensionVariantType p_type, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstVariantPtr p_script);
typedef GDExtensionVariantPtr (*GDExtensionInterfaceDictionaryOperatorIndex)(GDExtensionTypePtr p_self, GDExtensionConstVariantPtr p_key);
typedef GDExtensionVariantPtr (*GDExtensionInterfaceDictionaryOperatorIndexConst)(GDExtensionConstTypePtr p_self, GDExtensionConstVariantPtr p_key);
typedef void (*GDExtensionInterfaceDictionarySetTyped)(GDExtensionTypePtr p_self, GDExtensionVariantType p_key_type, GDExtensionConstStringNamePtr p_key_class_name, GDExtensionConstVariantPtr p_key_script, GDExtensionVariantType p_value_type, GDExtensionConstStringNamePtr p_value_class_name, GDExtensionConstVariantPtr p_value_script);
typedef void (*GDExtensionInterfaceObjectMethodBindCall)(GDExtensionMethodBindPtr p_method_bind, GDExtensionObjectPtr p_instance, const GDExtensionConstVariantPtr* p_args, GDExtensionInt p_arg_count, GDExtensionUninitializedVariantPtr r_ret, GDExtensionCallError* r_error);
typedef void (*GDExtensionInterfaceObjectMethodBindPtrcall)(GDExtensionMethodBindPtr p_method_bind, GDExtensionObjectPtr p_instance, const GDExtensionConstTypePtr* p_args, GDExtensionTypePtr r_ret);
typedef void (*GDExtensionInterfaceObjectDestroy)(GDExtensionObjectPtr p_o);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceGlobalGetSingleton)(GDExtensionConstStringNamePtr p_name);
typedef void* (*GDExtensionInterfaceObjectGetInstanceBinding)(GDExtensionObjectPtr p_o, void* p_token, const GDExtensionInstanceBindingCallbacks* p_callbacks);
typedef void (*GDExtensionInterfaceObjectSetInstanceBinding)(GDExtensionObjectPtr p_o, void* p_token, void* p_binding, const GDExtensionInstanceBindingCallbacks* p_callbacks);
typedef void (*GDExtensionInterfaceObjectFreeInstanceBinding)(GDExtensionObjectPtr p_o, void* p_token);
typedef void (*GDExtensionInterfaceObjectSetInstance)(GDExtensionObjectPtr p_o, GDExtensionConstStringNamePtr p_classname, GDExtensionClassInstancePtr p_instance);
typedef GDExtensionBool (*GDExtensionInterfaceObjectGetClassName)(GDExtensionConstObjectPtr p_object, GDExtensionClassLibraryPtr p_library, GDExtensionUninitializedStringNamePtr r_class_name);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceObjectCastTo)(GDExtensionConstObjectPtr p_object, void* p_class_tag);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceObjectGetInstanceFromId)(GDObjectInstanceID p_instance_id);
typedef GDObjectInstanceID (*GDExtensionInterfaceObjectGetInstanceId)(GDExtensionConstObjectPtr p_object);
typedef GDExtensionBool (*GDExtensionInterfaceObjectHasScriptMethod)(GDExtensionConstObjectPtr p_object, GDExtensionConstStringNamePtr p_method);
typedef void (*GDExtensionInterfaceObjectCallScriptMethod)(GDExtensionObjectPtr p_object, GDExtensionConstStringNamePtr p_method, const GDExtensionConstVariantPtr* p_args, GDExtensionInt p_argument_count, GDExtensionUninitializedVariantPtr r_return, GDExtensionCallError* r_error);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceRefGetObject)(GDExtensionConstRefPtr p_ref);
typedef void (*GDExtensionInterfaceRefSetObject)(GDExtensionRefPtr p_ref, GDExtensionObjectPtr p_object);
typedef GDExtensionScriptInstancePtr (*GDExtensionInterfaceScriptInstanceCreate)(const GDExtensionScriptInstanceInfo* p_info, GDExtensionScriptInstanceDataPtr p_instance_data);
typedef GDExtensionScriptInstancePtr (*GDExtensionInterfaceScriptInstanceCreate2)(const GDExtensionScriptInstanceInfo2* p_info, GDExtensionScriptInstanceDataPtr p_instance_data);
typedef GDExtensionScriptInstancePtr (*GDExtensionInterfaceScriptInstanceCreate3)(const GDExtensionScriptInstanceInfo3* p_info, GDExtensionScriptInstanceDataPtr p_instance_data);
typedef GDExtensionScriptInstancePtr (*GDExtensionInterfacePlaceholderScriptInstanceCreate)(GDExtensionObjectPtr p_language, GDExtensionObjectPtr p_script, GDExtensionObjectPtr p_owner);
typedef void (*GDExtensionInterfacePlaceholderScriptInstanceUpdate)(GDExtensionScriptInstancePtr p_placeholder, GDExtensionConstTypePtr p_properties, GDExtensionConstTypePtr p_values);
typedef GDExtensionScriptInstanceDataPtr (*GDExtensionInterfaceObjectGetScriptInstance)(GDExtensionConstObjectPtr p_object, GDExtensionObjectPtr p_language);
typedef void (*GDExtensionInterfaceObjectSetScriptInstance)(GDExtensionObjectPtr p_object, GDExtensionScriptInstanceDataPtr p_script_instance);
typedef void (*GDExtensionInterfaceCallableCustomCreate)(GDExtensionUninitializedTypePtr r_callable, GDExtensionCallableCustomInfo* p_callable_custom_info);
typedef void (*GDExtensionInterfaceCallableCustomCreate2)(GDExtensionUninitializedTypePtr r_callable, GDExtensionCallableCustomInfo2* p_callable_custom_info);
typedef void* (*GDExtensionInterfaceCallableCustomGetUserdata)(GDExtensionConstTypePtr p_callable, void* p_token);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceClassdbConstructObject)(GDExtensionConstStringNamePtr p_classname);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceClassdbConstructObject2)(GDExtensionConstStringNamePtr p_classname);
typedef GDExtensionObjectPtr (*GDExtensionInterfaceClassdbConstructObject3)(GDExtensionConstStringNamePtr p_classname);
typedef GDExtensionMethodBindPtr (*GDExtensionInterfaceClassdbGetMethodBind)(GDExtensionConstStringNamePtr p_classname, GDExtensionConstStringNamePtr p_methodname, GDExtensionInt p_hash);
typedef void* (*GDExtensionInterfaceClassdbGetClassTag)(GDExtensionConstStringNamePtr p_classname);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass2)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo2* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass3)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo3* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass4)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo4* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass5)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo5* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClass6)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_parent_class_name, const GDExtensionClassCreationInfo6* p_extension_funcs);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassMethod)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, const GDExtensionClassMethodInfo* p_method_info);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassVirtualMethod)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, const GDExtensionClassVirtualMethodInfo* p_method_info);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassIntegerConstant)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_enum_name, GDExtensionConstStringNamePtr p_constant_name, GDExtensionInt p_constant_value, GDExtensionBool p_is_bitfield);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassProperty)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, const GDExtensionPropertyInfo* p_info, GDExtensionConstStringNamePtr p_setter, GDExtensionConstStringNamePtr p_getter);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassPropertyIndexed)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, const GDExtensionPropertyInfo* p_info, GDExtensionConstStringNamePtr p_setter, GDExtensionConstStringNamePtr p_getter, GDExtensionInt p_index);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassPropertyGroup)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringPtr p_group_name, GDExtensionConstStringPtr p_prefix);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassPropertySubgroup)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringPtr p_subgroup_name, GDExtensionConstStringPtr p_prefix);
typedef void (*GDExtensionInterfaceClassdbRegisterExtensionClassSignal)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name, GDExtensionConstStringNamePtr p_signal_name, const GDExtensionPropertyInfo* p_argument_info, GDExtensionInt p_argument_count);
typedef void (*GDExtensionInterfaceClassdbUnregisterExtensionClass)(GDExtensionClassLibraryPtr p_library, GDExtensionConstStringNamePtr p_class_name);
typedef void (*GDExtensionInterfaceGetLibraryPath)(GDExtensionClassLibraryPtr p_library, GDExtensionUninitializedStringPtr r_path);
typedef void (*GDExtensionInterfaceEditorAddPlugin)(GDExtensionConstStringNamePtr p_class_name);
typedef void (*GDExtensionInterfaceEditorRemovePlugin)(GDExtensionConstStringNamePtr p_class_name);
typedef void (*GDExtensionInterfaceEditorHelpLoadXmlFromUtf8Chars)(const char* p_data);
typedef void (*GDExtensionInterfaceEditorHelpLoadXmlFromUtf8CharsAndLen)(const char* p_data, GDExtensionInt p_size);
typedef void (*GDExtensionInterfaceEditorRegisterGetClassesUsedCallback)(GDExtensionClassLibraryPtr p_library, GDExtensionEditorGetClassesUsedCallback p_callback);
typedef void (*GDExtensionInterfaceRegisterMainLoopCallbacks)(GDExtensionClassLibraryPtr p_library, const GDExtensionMainLoopCallbacks* p_callbacks);

#ifdef __cplusplus
}
#endif
