# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# The names Metal's and Direct3D's compilers take from a shader, measured by
# tools/gen_shader_words.py, which says what each list holds. Do not edit it.
#
# A signature is a letter a parameter, its type's (METAL_TYPES and HLSL_TYPES
# in tools/gen_shader_words.py), then 1 for a scalar or v for a vector, and &
# for an out parameter.

# METAL begins.
METAL_WORDS = frozenset("""
CHAR_BIT CHAR_MAX CHAR_MIN FLT_DECIMAL_DIG FLT_DIG FLT_EPSILON FLT_MANT_DIG FLT_MAX
FLT_MAX_10_EXP FLT_MAX_EXP FLT_MIN FLT_MIN_10_EXP FLT_MIN_EXP FLT_RADIX FP_ILOGB0 FP_ILOGBNAN
HALF_DECIMAL_DIG HALF_DIG HALF_EPSILON HALF_MANT_DIG HALF_MAX HALF_MAX_10_EXP HALF_MAX_EXP
HALF_MIN HALF_MIN_10_EXP HALF_MIN_EXP HALF_RADIX HUGE_VALF HUGE_VALH INFINITY INT_MAX INT_MIN
LONG_MAX LONG_MIN MAXFLOAT MAXHALF METAL_ASM METAL_CONST METAL_CONSTEXPR_SINCE_MTL_400
METAL_CONSTEXPR_SINCE_MTL_410 METAL_EXPLICIT METAL_FUNC METAL_IMPLICIT METAL_INTERNAL
METAL_MAYBE_UNDEF METAL_NON_NULL_RETURN METAL_NOTHROW METAL_PURE M_1_PI_F M_1_PI_H M_2_PI_F
M_2_PI_H M_2_SQRTPI_F M_2_SQRTPI_H M_E_F M_E_H M_LN10_F M_LN10_H M_LN2_F M_LN2_H M_LOG10E_F
M_LOG10E_H M_LOG2E_F M_LOG2E_H M_PI_2_F M_PI_2_H M_PI_4_F M_PI_4_H M_PI_F M_PI_H M_SQRT1_2_F
M_SQRT1_2_H M_SQRT2_F M_SQRT2_H NAN SCHAR_MAX SCHAR_MIN SHRT_MAX SHRT_MIN UCHAR_MAX UINT_MAX
ULONG_MAX USHRT_MAX _Float16 alignas alignof and and_eq as_type asm auto bitand bitor bool
break case catch char char16_t char32_t class compl const const_cast constant constexpr
continue decltype default delete device do double dynamic_cast else enum explicit export extern
false float for fragment friend goto half if inline int kernel long mutable namespace new
noexcept not not_eq nullptr object_data operator or or_eq private protected public ray_data
register reinterpret_cast return short signed sizeof static static_assert static_cast struct
switch template this thread thread_local threadgroup threadgroup_imageblock throw true try
typedef typeid typename union unsigned using vertex virtual void volatile wchar_t while xor
xor_eq
""".split())

METAL_NAMES = frozenset("""
METAL_ALIGN METAL_ARG_UNIFORM METAL_CONST_ARG METAL_DEPRECATED METAL_ENABLE_IF
METAL_OS_LOG_FORMAT METAL_RELAXED_ORDER METAL_UNAVAILABLE METAL_VALID_LEVEL_ARG
METAL_VALID_LOD_ARG METAL_VALID_RENDER_TARGET METAL_ZERO_ARG
MTLAccelerationStructureInstanceDescriptor
MTLAccelerationStructureInstanceOptionDisableTriangleCulling
MTLAccelerationStructureInstanceOptionNonOpaque MTLAccelerationStructureInstanceOptionNone
MTLAccelerationStructureInstanceOptionOpaque
MTLAccelerationStructureInstanceOptionTriangleFrontFacingWindingCounterClockwise
MTLAccelerationStructureInstanceOptions MTLAccelerationStructureMotionInstanceDescriptor
MTLAccelerationStructureUserIDInstanceDescriptor MTLDispatchThreadgroupsIndirectArguments
MTLDispatchThreadsIndirectArguments MTLDrawIndexedPrimitivesIndirectArguments
MTLDrawPatchIndirectArguments MTLDrawPrimitivesIndirectArguments
MTLIndirectCommandBufferExecutionRange MTLMotionBorderMode MTLMotionBorderModeClamp
MTLMotionBorderModeVanish MTLPackedFloat3 MTLPackedFloat4x3 MTLQuadTessellationFactorsHalf
MTLTriangleTessellationFactorsHalf _atomic _atomic_storage_type _binop_uniform_constraints_t
_binop_uniform_l_constraints_t _binop_uniform_r_constraints_t _command _conjunction
_constarg_traits _deleted_operators _depth2d _depth2d_array _depth2d_array_gather
_depth2d_array_read _depth2d_array_sample _depth2d_gather _depth2d_ms _depth2d_ms_array
_depth2d_ms_array_read _depth2d_ms_read _depth2d_read _depth2d_sample _depthcube
_depthcube_array _depthcube_array_gather _depthcube_array_read _depthcube_array_sample
_depthcube_gather _depthcube_read _depthcube_sample _disjunction _fp_encoding_traits
_fp_encoding_traits_impl _fp_numeric_limits_impl_base _fp_range_traits _fp_range_traits_impl
_imageblock_base _imageblock_slice_base _inc_dec_uniform_constraints_t
_int_numeric_limits_impl_base _integer_sequence _is_arg_uniform _is_arithmetic_impl
_is_color_texture_channel_impl _is_color_texture_imageblock_slice_storage_valid_impl
_is_convertible_to_bool _is_depth_texture_channel_impl _is_explicit_convertible
_is_explicit_convertible_impl _is_explicit_convertible_v
_is_explicit_layout_imageblock_slice_storage_impl _is_explicit_layout_imageblock_struct_impl
_is_floating_point_impl _is_implicit_layout_imageblock_slice_storage_impl
_is_implicit_layout_imageblock_struct_impl _is_integral_impl _is_metal_buffer_pointee_impl
_is_pixel_data_impl _is_pixel_type _is_pointer_impl _is_sampler_init_type _is_scalar_impl
_is_uniform_impl _is_valid_copy_assign _is_valid_copy_assign_access _is_valid_default_construct
_is_valid_default_construct_access _is_valid_depth_query _is_valid_depth_query_access
_is_valid_gather _is_valid_gather_access _is_valid_imageblock_slice_write
_is_valid_imageblock_slice_write_access _is_valid_ms_query _is_valid_ms_query_access
_is_valid_read _is_valid_read_access _is_valid_sample _is_valid_sample_access
_is_valid_texture_buffer_query _is_valid_texture_buffer_query_access _is_valid_write
_is_valid_write_access _is_vector_impl _make_bool _make_bool_impl _make_bool_t
_make_integer_sequence _make_pixel_explicit_convert _make_pixel_explicit_convert_impl
_make_pixel_explicit_convert_t _make_scalar_impl _make_signed_impl _make_unsigned_impl
_mesh_primitive_ext _mesh_vertex_ext _numeric_limits_impl _op_assign_uniform_constraints_t
_pixel_type _pixel_type_traits _r16snorm_tag _r16unorm_tag _r8snorm_tag _r8unorm_tag
_remove_pointer_impl _remove_reference_impl _rg11b10f_tag _rg16snorm_tag _rg16unorm_tag
_rg8snorm_tag _rg8unorm_tag _rgb10a2_tag _rgb9e5_tag _rgba16snorm_tag _rgba16unorm_tag
_rgba8snorm_tag _rgba8unorm_tag _sampler_state _srgba8unorm_tag _texture1d _texture1d_array
_texture1d_array_read _texture1d_array_sample _texture1d_array_write _texture1d_read
_texture1d_sample _texture1d_write _texture2d _texture2d_array _texture2d_array_gather
_texture2d_array_read _texture2d_array_sample _texture2d_array_write _texture2d_gather
_texture2d_ms _texture2d_ms_array _texture2d_ms_array_read _texture2d_ms_read _texture2d_read
_texture2d_sample _texture2d_write _texture3d _texture3d_read _texture3d_sample
_texture3d_write _texture_buffer _texture_buffer_read _texture_buffer_write _texturecube
_texturecube_array _texturecube_array_gather _texturecube_array_read _texturecube_array_sample
_texturecube_array_write _texturecube_gather _texturecube_read _texturecube_sample
_texturecube_write _unop_uniform_constraints_t _valid_atomic_element_type
_valid_fetch_add_sub_type _valid_fetch_other_type _valid_max_type _valid_min_type
_valid_non_fetch_type _vec_elements_impl _vec_numeric_limits_impl_base access address array
array_ref assert atomic atomic_bool atomic_float atomic_int atomic_uint atomic_ulong bias
bool16 bool2 bool3 bool4 bool8 bool_constant border_color char16 char2 char3 char4 char8
command_buffer compare_func complex component compute_command compute_pipeline_state
conditional conditional_t conjunction conjunction_v coord denorm_absent denorm_indeterminate
denorm_present depth2d depth2d_array depth2d_ms depth2d_ms_array depthcube depthcube_array
disjunction disjunction_v divides double16 double2 double3 double4 double8 enable_if
enable_if_t false_type fast filter float16 float2 float2x2 float2x3 float2x4 float3 float3x2
float3x3 float3x4 float4 float4x2 float4x3 float4x4 float8 float_denorm_style float_round_style
gradient2d gradient3d gradientcube half16 half2 half2x2 half2x3 half2x4 half3 half3x2 half3x3
half3x4 half4 half4x2 half4x3 half4x4 half8 imageblock imageblock_data_rate imageblock_layout
imageblock_layout_explicit imageblock_layout_implicit imageblock_layout_t imageblock_slice
imaginary initializer_list int16 int16_t int2 int3 int32_t int4 int64_t int8 int8_t
integer_sequence integral_constant interpolant interpolation intptr_t is_arithmetic
is_arithmetic_v is_class is_class_v is_color_texture_channel is_color_texture_channel_v
is_color_texture_imageblock_slice_storage_valid
is_color_texture_imageblock_slice_storage_valid_v is_const is_const_v is_convertible
is_convertible_v is_depth_texture_channel is_depth_texture_channel_v is_enum is_enum_v
is_explicit_layout_imageblock_slice_storage is_explicit_layout_imageblock_slice_storage_v
is_explicit_layout_imageblock_struct is_explicit_layout_imageblock_struct_v is_floating_point
is_floating_point_v is_function is_function_constant_defined is_function_v
is_implicit_layout_imageblock_slice_storage is_implicit_layout_imageblock_slice_storage_v
is_implicit_layout_imageblock_struct is_implicit_layout_imageblock_struct_v is_integral
is_integral_v is_lvalue_reference is_lvalue_reference_v is_metal_buffer is_metal_buffer_pointee
is_metal_buffer_pointee_v is_metal_buffer_v is_pixel_data is_pixel_data_v is_pointer
is_pointer_v is_same is_same_v is_scalar is_scalar_v is_signed is_signed_v
is_simdgroup_matrix_element is_simdgroup_matrix_element_v is_uniform is_uniform_v is_unsigned
is_unsigned_v is_vector is_vector_v level llong llong16 llong2 llong3 llong4 llong8 lod_clamp
long16 long2 long3 long4 long8 mag_filter main make_integer_sequence make_scalar make_scalar_t
make_signed make_signed_t make_unsigned make_unsigned_t matrix matrix_float2x2 matrix_float2x3
matrix_float2x4 matrix_float3x2 matrix_float3x3 matrix_float3x4 matrix_float4x2 matrix_float4x3
matrix_float4x4 matrix_half2x2 matrix_half2x3 matrix_half2x4 matrix_half3x2 matrix_half3x3
matrix_half3x4 matrix_half4x2 matrix_half4x3 matrix_half4x4 max_anisotropy mem_flags
memory_order memory_order_relaxed mesh mesh_grid_properties metal min_filter min_lod_clamp
minus mip_filter multiplies numeric_limits packed_bool16 packed_bool2 packed_bool3 packed_bool4
packed_bool8 packed_char16 packed_char2 packed_char3 packed_char4 packed_char8 packed_double16
packed_double2 packed_double3 packed_double4 packed_double8 packed_float16 packed_float2
packed_float3 packed_float4 packed_float8 packed_half16 packed_half2 packed_half3 packed_half4
packed_half8 packed_int16 packed_int2 packed_int3 packed_int4 packed_int8 packed_llong16
packed_llong2 packed_llong3 packed_llong4 packed_llong8 packed_long16 packed_long2 packed_long3
packed_long4 packed_long8 packed_quad16 packed_quad2 packed_quad3 packed_quad4 packed_quad8
packed_short16 packed_short2 packed_short3 packed_short4 packed_short8 packed_uchar16
packed_uchar2 packed_uchar3 packed_uchar4 packed_uchar8 packed_uint16 packed_uint2 packed_uint3
packed_uint4 packed_uint8 packed_ullong16 packed_ullong2 packed_ullong3 packed_ullong4
packed_ullong8 packed_ulong16 packed_ulong2 packed_ulong3 packed_ulong4 packed_ulong8
packed_ushort16 packed_ushort2 packed_ushort3 packed_ushort4 packed_ushort8 packed_vec
patch_control_point plus precise primitive_type ptrdiff_t quad quad16 quad2 quad3 quad4 quad8
quad_vote r16snorm r16unorm r8snorm r8unorm r_address rasterization_rate_map_data
rasterization_rate_map_decoder raytracing reduction remove_addrspace remove_addrspace_t
remove_const remove_const_t remove_cv remove_cv_t remove_pointer remove_pointer_t
remove_reference remove_reference_t remove_uniform remove_uniform_t remove_volatile
remove_volatile_t render_command render_pipeline_state rg11b10f rg16snorm rg16unorm rg8snorm
rg8unorm rgb10a2 rgb9e5 rgba16snorm rgba16unorm rgba8snorm rgba8unorm round_indeterminate
round_to_nearest round_toward_infinity round_toward_neg_infinity round_toward_zero s_address
sampler short16 short2 short3 short4 short8 simd simd_bool16 simd_bool2 simd_bool3 simd_bool4
simd_bool8 simd_char16 simd_char2 simd_char3 simd_char4 simd_char8 simd_double16 simd_double2
simd_double3 simd_double4 simd_double8 simd_float16 simd_float2 simd_float2x2 simd_float2x3
simd_float2x4 simd_float3 simd_float3x2 simd_float3x3 simd_float3x4 simd_float4 simd_float4x2
simd_float4x3 simd_float4x4 simd_float8 simd_half16 simd_half2 simd_half2x2 simd_half2x3
simd_half2x4 simd_half3 simd_half3x2 simd_half3x3 simd_half3x4 simd_half4 simd_half4x2
simd_half4x3 simd_half4x4 simd_half8 simd_int16 simd_int2 simd_int3 simd_int4 simd_int8
simd_long16 simd_long2 simd_long3 simd_long4 simd_long8 simd_packed_bool16 simd_packed_bool2
simd_packed_bool3 simd_packed_bool4 simd_packed_bool8 simd_packed_char16 simd_packed_char2
simd_packed_char3 simd_packed_char4 simd_packed_char8 simd_packed_double16 simd_packed_double2
simd_packed_double3 simd_packed_double4 simd_packed_double8 simd_packed_float16
simd_packed_float2 simd_packed_float3 simd_packed_float4 simd_packed_float8 simd_packed_half16
simd_packed_half2 simd_packed_half3 simd_packed_half4 simd_packed_half8 simd_packed_int16
simd_packed_int2 simd_packed_int3 simd_packed_int4 simd_packed_int8 simd_packed_long16
simd_packed_long2 simd_packed_long3 simd_packed_long4 simd_packed_long8 simd_packed_quad16
simd_packed_quad2 simd_packed_quad3 simd_packed_quad4 simd_packed_quad8 simd_packed_short16
simd_packed_short2 simd_packed_short3 simd_packed_short4 simd_packed_short8 simd_packed_uchar16
simd_packed_uchar2 simd_packed_uchar3 simd_packed_uchar4 simd_packed_uchar8 simd_packed_uint16
simd_packed_uint2 simd_packed_uint3 simd_packed_uint4 simd_packed_uint8 simd_packed_ulong16
simd_packed_ulong2 simd_packed_ulong3 simd_packed_ulong4 simd_packed_ulong8
simd_packed_ushort16 simd_packed_ushort2 simd_packed_ushort3 simd_packed_ushort4
simd_packed_ushort8 simd_quad16 simd_quad2 simd_quad3 simd_quad4 simd_quad8 simd_short16
simd_short2 simd_short3 simd_short4 simd_short8 simd_uchar16 simd_uchar2 simd_uchar3
simd_uchar4 simd_uchar8 simd_uint16 simd_uint2 simd_uint3 simd_uint4 simd_uint8 simd_ulong16
simd_ulong2 simd_ulong3 simd_ulong4 simd_ulong8 simd_ushort16 simd_ushort2 simd_ushort3
simd_ushort4 simd_ushort8 simd_vote simdgroup_float8x8 simdgroup_half8x8 simdgroup_matrix
size_t sparse_color srgba8unorm t_address texture1d texture1d_array texture2d texture2d_array
texture2d_ms texture2d_ms_array texture3d texture_buffer texturecube texturecube_array topology
true_type uchar uchar16 uchar2 uchar3 uchar4 uchar8 uint uint16 uint16_t uint2 uint3 uint32_t
uint4 uint64_t uint8 uint8_t uintptr_t ullong ullong16 ullong2 ullong3 ullong4 ullong8 ulong
ulong16 ulong2 ulong3 ulong4 ulong8 underlying_type underlying_type_t uniform ushort ushort16
ushort2 ushort3 ushort4 ushort8 vec vec_elements vec_elements_v vector_bool16 vector_bool2
vector_bool3 vector_bool4 vector_bool8 vector_char16 vector_char2 vector_char3 vector_char4
vector_char8 vector_double16 vector_double2 vector_double3 vector_double4 vector_double8
vector_float16 vector_float2 vector_float3 vector_float4 vector_float8 vector_half16
vector_half2 vector_half3 vector_half4 vector_half8 vector_int16 vector_int2 vector_int3
vector_int4 vector_int8 vector_long16 vector_long2 vector_long3 vector_long4 vector_long8
vector_quad16 vector_quad2 vector_quad3 vector_quad4 vector_quad8 vector_short16 vector_short2
vector_short3 vector_short4 vector_short8 vector_uchar16 vector_uchar2 vector_uchar3
vector_uchar4 vector_uchar8 vector_uint16 vector_uint2 vector_uint3 vector_uint4 vector_uint8
vector_ulong16 vector_ulong2 vector_ulong3 vector_ulong4 vector_ulong8 vector_ushort16
vector_ushort2 vector_ushort3 vector_ushort4 vector_ushort8 visible_function_table winding
""".split())

METAL_OBJECTS = frozenset("""
_build_sampler_state _determinant_impl _get_sampler_state _is_any_of _is_zero
_make_accumulation _make_determinant_rows _make_filled_matrix_impl _matrix_matrix_product_impl
_matrix_scalar_division_impl _matrix_scalar_product_impl _matrix_vector_product_impl
_remove_determinant_row _transpose_impl _transpose_row _vector_matrix_product_impl abs absdiff
acos acosh addsat all any asin asinh atan atan2 atanh atomic_compare_exchange_weak_explicit
atomic_exchange_explicit atomic_fetch_add_explicit atomic_fetch_and_explicit
atomic_fetch_max_explicit atomic_fetch_min_explicit atomic_fetch_or_explicit
atomic_fetch_sub_explicit atomic_fetch_xor_explicit atomic_load_explicit atomic_max_explicit
atomic_min_explicit atomic_store_explicit ceil clamp clz copysign cos cosh cospi cross ctz
declval determinant dfdx dfdy discard_fragment distance distance_squared divide dot exp exp10
exp2 extract_bits fabs faceforward fdim floor fma fmax fmax3 fmedian3 fmin fmin3 fmod fract
frexp fwidth get_num_samples get_sample_position hadd ilogb insert_bits is_null_texture
is_null_visible_function_table isfinite isinf isnan isnormal isordered isunordered ldexp length
length_squared log log10 log2 mad24 madhi madsat make_array_ref make_filled_matrix
make_filled_simdgroup_matrix make_uniform max max3 median3 min min3 mix modf move mul24 mulhi
normalize pack_float_to_snorm2x16 pack_float_to_snorm4x8 pack_float_to_srgb_unorm4x8
pack_float_to_unorm10a2 pack_float_to_unorm2x16 pack_float_to_unorm4x8 pack_float_to_unorm565
pack_half_to_snorm2x16 pack_half_to_snorm4x8 pack_half_to_srgb_unorm4x8 pack_half_to_unorm10a2
pack_half_to_unorm2x16 pack_half_to_unorm4x8 pack_half_to_unorm565 popcount pow powr
quad_active_threads_mask quad_all quad_and quad_any quad_ballot quad_broadcast
quad_broadcast_first quad_is_first quad_is_helper_thread quad_max quad_min quad_or
quad_prefix_exclusive_product quad_prefix_exclusive_sum quad_prefix_inclusive_product
quad_prefix_inclusive_sum quad_product quad_shuffle quad_shuffle_and_fill_down
quad_shuffle_and_fill_up quad_shuffle_down quad_shuffle_rotate_down quad_shuffle_rotate_up
quad_shuffle_up quad_shuffle_xor quad_sum quad_xor reflect refract reverse_bits rhadd rint
rotate round rsqrt saturate select sign signbit simd_active_threads_mask simd_all simd_and
simd_any simd_ballot simd_broadcast simd_broadcast_first simd_is_first simd_is_helper_thread
simd_max simd_min simd_or simd_prefix_exclusive_product simd_prefix_exclusive_sum
simd_prefix_inclusive_product simd_prefix_inclusive_sum simd_product simd_shuffle
simd_shuffle_and_fill_down simd_shuffle_and_fill_up simd_shuffle_down simd_shuffle_rotate_down
simd_shuffle_rotate_up simd_shuffle_up simd_shuffle_xor simd_sum simd_xor simdgroup_barrier
simdgroup_load simdgroup_multiply simdgroup_multiply_accumulate simdgroup_store sin sincos sinh
sinpi smoothstep sqrt step subsat tan tanh tanpi threadgroup_barrier transpose trunc
unpack_snorm2x16_to_float unpack_snorm2x16_to_half unpack_snorm4x8_to_float
unpack_snorm4x8_to_half unpack_unorm10a2_to_float unpack_unorm10a2_to_half
unpack_unorm2x16_to_float unpack_unorm2x16_to_half unpack_unorm4x8_srgb_to_float
unpack_unorm4x8_srgb_to_half unpack_unorm4x8_to_float unpack_unorm4x8_to_half
unpack_unorm565_to_float unpack_unorm565_to_half
""".split())

METAL_FUNCTIONS = (
    ("""
_is_zero get_sample_position unpack_snorm2x16_to_float unpack_snorm2x16_to_half
unpack_snorm4x8_to_float unpack_snorm4x8_to_half unpack_unorm10a2_to_float
unpack_unorm10a2_to_half unpack_unorm2x16_to_float unpack_unorm2x16_to_half
unpack_unorm4x8_srgb_to_float unpack_unorm4x8_srgb_to_half unpack_unorm4x8_to_float
unpack_unorm4x8_to_half
""", """
u1
"""),
    ("""
abs
""", """
c1 cv d1 dv f1 fv h1 hv i1 iv l1 lv m1 mv s1 sv t1 tv u1 uv
"""),
    ("""
absdiff addsat hadd mulhi rhadd rotate subsat
""", """
c1c1 cvcv d1d1 dvdv i1i1 iviv l1l1 lvlv m1m1 mvmv s1s1 svsv t1t1 tvtv u1u1 uvuv
"""),
    ("""
acos acosh asin asinh atan atanh ceil cos cosh cospi dfdx dfdy exp exp10 exp2 fabs floor fract
fwidth ilogb isfinite isinf isnan isnormal log log10 log2 rint round rsqrt saturate sign
signbit sin sinh sinpi sqrt tan tanh tanpi trunc
""", """
f1 fv h1 hv
"""),
    ("""
all any
""", """
b1 bv
"""),
    ("""
atan2 copysign divide fdim fmax fmin fmod isordered isunordered modf pow powr sincos step
""", """
f1f1 f1f1& fvfv fvfv& h1h1 h1h1& hvhv hvhv&
"""),
    ("""
clamp max3 median3 min3
""", """
c1c1c1 cvcvcv d1d1d1 dvdvdv f1f1f1 fvfvfv h1h1h1 hvhvhv i1i1i1 iviviv l1l1l1 lvlvlv m1m1m1
mvmvmv s1s1s1 svsvsv t1t1t1 tvtvtv u1u1u1 uvuvuv
"""),
    ("""
clz ctz popcount reverse_bits
""", """
c1 cv d1 dv i1 iv l1 lv m1 mv s1 sv t1 tv u1 uv
"""),
    ("""
cross distance distance_squared dot reflect
""", """
fvfv fvfv& hvhv hvhv&
"""),
    ("""
extract_bits
""", """
i1u1u1 ivu1u1 s1u1u1 svu1u1 t1u1u1 tvu1u1 u1u1u1 uvu1u1
"""),
    ("""
faceforward
""", """
fvfvfv hvhvhv
"""),
    ("""
fma fmax3 fmedian3 fmin3 mix smoothstep
""", """
f1f1f1 fvfvfv h1h1h1 hvhvhv
"""),
    ("""
frexp ldexp
""", """
f1i1 f1i1& fviv fviv& h1i1 h1i1& hviv hviv&
"""),
    ("""
insert_bits
""", """
u1u1u1u1
"""),
    ("""
length length_squared normalize
""", """
fv hv
"""),
    ("""
mad24
""", """
i1i1i1 iviviv u1u1u1 uvuvuv
"""),
    ("""
madhi madsat
""", """
c1c1c1 cvcvcv d1d1d1 dvdvdv i1i1i1 iviviv l1l1l1 lvlvlv m1m1m1 mvmvmv s1s1s1 svsvsv t1t1t1
tvtvtv u1u1u1 uvuvuv
"""),
    ("""
max min
""", """
c1c1 cvcv d1d1 dvdv f1f1 f1f1& fvfv fvfv& h1h1 h1h1& hvhv hvhv& i1i1 iviv l1l1 lvlv m1m1 mvmv
s1s1 svsv t1t1 tvtv u1u1 uvuv
"""),
    ("""
mul24
""", """
i1i1 iviv u1u1 uvuv
"""),
    ("""
pack_float_to_unorm565
""", """
fv
"""),
    ("""
pack_half_to_unorm565
""", """
hv
"""),
    ("""
quad_all quad_any quad_ballot simd_all simd_any simd_ballot
""", """
b1
"""),
    ("""
refract
""", """
fvfvf1 hvhvh1
"""),
    ("""
select
""", """
b1b1b1 bvbvbv f1f1b1 fvfvbv h1h1b1 hvhvbv i1i1b1 ivivbv s1s1b1 svsvbv t1t1b1 tvtvbv u1u1b1
uvuvbv
"""),
    ("""
unpack_unorm565_to_float unpack_unorm565_to_half
""", """
t1
"""),
)
# METAL ends.

# HLSL begins.
HLSL_WORDS = frozenset("""
Technique _Alignas _Alignof _Complex _Decimal128 _Decimal32 _Decimal64 _Generic _Imaginary
_Nonnull _Noreturn _Null_unspecified _Nullable _Pragma _Static_assert _Thread_local asm auto
bool break case catch cbuffer centroid char class column_major const const_cast continue
default delete discard do double dynamic_cast else enum explicit export extern false float for
friend goto groupshared if in inline inout int interface line lineadj linear long mutable
namespace new nointerpolation noperspective operator out packoffset point private protected
public register reinterpret_cast return row_major sampler_state short sizeof static static_cast
struct switch tbuffer technique technique10 technique11 template this throw triangle
triangleadj true try typedef typename uniform union unorm unsigned using virtual void volatile
wchar_t while
""".split())

HLSL_NAMES = frozenset("""
ALL_MEMORY AppendStructuredBuffer BARRIER_SEMANTIC_FLAG Buffer CANDIDATE_NON_OPAQUE_TRIANGLE
CANDIDATE_PROCEDURAL_PRIMITIVE CANDIDATE_TYPE COMMITTED_NOTHING
COMMITTED_PROCEDURAL_PRIMITIVE_HIT COMMITTED_STATUS COMMITTED_TRIANGLE_HIT ConstantBuffer
ConsumeStructuredBuffer DEVICE_SCOPE DispatchNodeInputRecord FeedbackTexture2D
FeedbackTexture2DArray GROUP_SCOPE GROUP_SHARED_MEMORY GROUP_SYNC GroupNodeInputRecords
GroupNodeOutputRecords HIT_KIND_NONE HIT_KIND_TRIANGLE_BACK_FACE HIT_KIND_TRIANGLE_FRONT_FACE
InputPatch LineStream MEMORY_TYPE_FLAG NODE_INPUT_MEMORY NODE_OUTPUT_MEMORY NodeOutput
NodeOutputArray OutputPatch PointStream RAYQUERY_FLAG RAYQUERY_FLAG_ALLOW_OPACITY_MICROMAPS
RAYQUERY_FLAG_NONE RAYTRACING_PIPELINE_FLAG_ALLOW_OPACITY_MICROMAPS
RAYTRACING_PIPELINE_FLAG_NONE RAYTRACING_PIPELINE_FLAG_SKIP_PROCEDURAL_PRIMITIVES
RAYTRACING_PIPELINE_FLAG_SKIP_TRIANGLES RAY_FLAG RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH
RAY_FLAG_CULL_BACK_FACING_TRIANGLES RAY_FLAG_CULL_FRONT_FACING_TRIANGLES
RAY_FLAG_CULL_NON_OPAQUE RAY_FLAG_CULL_OPAQUE RAY_FLAG_FORCE_NON_OPAQUE
RAY_FLAG_FORCE_OMM_2_STATE RAY_FLAG_FORCE_OPAQUE RAY_FLAG_NONE RAY_FLAG_SKIP_CLOSEST_HIT_SHADER
RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES RAY_FLAG_SKIP_TRIANGLES REORDER_SCOPE RWBuffer
RWDispatchNodeInputRecord RWGroupNodeInputRecords RWStructuredBuffer RWTexture1D
RWTexture1DArray RWTexture2D RWTexture2DArray RWTexture2DMS RWTexture2DMSArray RWTexture3D
RWThreadNodeInputRecord RasterizerOrderedBuffer RasterizerOrderedStructuredBuffer
RasterizerOrderedTexture1D RasterizerOrderedTexture1DArray RasterizerOrderedTexture2D
RasterizerOrderedTexture2DArray RasterizerOrderedTexture3D RayQuery SAMPLER_FEEDBACK_MIN_MIP
SAMPLER_FEEDBACK_MIP_REGION_USED STATE_OBJECT_FLAG_ALLOW_STATE_OBJECT_ADDITIONS
StructuredBuffer SubpassInput SubpassInputMS Texture1D Texture1DArray Texture2D Texture2DArray
Texture2DMS Texture2DMSArray Texture3D TextureBuffer TextureCube TextureCubeArray
ThreadNodeInputRecord ThreadNodeOutputRecords TriangleStream UAV_MEMORY _Q bool1 bool1x1
bool1x2 bool1x3 bool1x4 bool2 bool2x1 bool2x2 bool2x3 bool2x4 bool3 bool3x1 bool3x2 bool3x3
bool3x4 bool4 bool4x1 bool4x2 bool4x3 bool4x4 classdesign double1 double1x1 double1x2 double1x3
double1x4 double2 double2x1 double2x2 double2x3 double2x4 double3 double3x1 double3x2 double3x3
double3x4 double4 double4x1 double4x2 double4x3 double4x4 dword dword1 dword1x1 dword1x2
dword1x3 dword1x4 dword2 dword2x1 dword2x2 dword2x3 dword2x4 dword3 dword3x1 dword3x2 dword3x3
dword3x4 dword4 dword4x1 dword4x2 dword4x3 dword4x4 dx enumerator float1 float1x1 float1x2
float1x3 float1x4 float2 float2x1 float2x2 float2x3 float2x4 float3 float32_t float32_t1
float32_t1x1 float32_t1x2 float32_t1x3 float32_t1x4 float32_t2 float32_t2x1 float32_t2x2
float32_t2x3 float32_t2x4 float32_t3 float32_t3x1 float32_t3x2 float32_t3x3 float32_t3x4
float32_t4 float32_t4x1 float32_t4x2 float32_t4x3 float32_t4x4 float3x1 float3x2 float3x3
float3x4 float4 float4x1 float4x2 float4x3 float4x4 float64_t float64_t1 float64_t1x1
float64_t1x2 float64_t1x3 float64_t1x4 float64_t2 float64_t2x1 float64_t2x2 float64_t2x3
float64_t2x4 float64_t3 float64_t3x1 float64_t3x2 float64_t3x3 float64_t3x4 float64_t4
float64_t4x1 float64_t4x2 float64_t4x3 float64_t4x4 half half1 half1x1 half1x2 half1x3 half1x4
half2 half2x1 half2x2 half2x3 half2x4 half3 half3x1 half3x2 half3x3 half3x4 half4 half4x1
half4x2 half4x3 half4x4 int1 int1x1 int1x2 int1x3 int1x4 int2 int2x1 int2x2 int2x3 int2x4 int3
int32_t int32_t1 int32_t1x1 int32_t1x2 int32_t1x3 int32_t1x4 int32_t2 int32_t2x1 int32_t2x2
int32_t2x3 int32_t2x4 int32_t3 int32_t3x1 int32_t3x2 int32_t3x3 int32_t3x4 int32_t4 int32_t4x1
int32_t4x2 int32_t4x3 int32_t4x4 int3x1 int3x2 int3x3 int3x4 int4 int4x1 int4x2 int4x3 int4x4
int64_t int64_t1 int64_t1x1 int64_t1x2 int64_t1x3 int64_t1x4 int64_t2 int64_t2x1 int64_t2x2
int64_t2x3 int64_t2x4 int64_t3 int64_t3x1 int64_t3x2 int64_t3x3 int64_t3x4 int64_t4 int64_t4x1
int64_t4x2 int64_t4x3 int64_t4x4 interleave matrix min10float min10float1 min10float1x1
min10float1x2 min10float1x3 min10float1x4 min10float2 min10float2x1 min10float2x2 min10float2x3
min10float2x4 min10float3 min10float3x1 min10float3x2 min10float3x3 min10float3x4 min10float4
min10float4x1 min10float4x2 min10float4x3 min10float4x4 min12int min12int1 min12int1x1
min12int1x2 min12int1x3 min12int1x4 min12int2 min12int2x1 min12int2x2 min12int2x3 min12int2x4
min12int3 min12int3x1 min12int3x2 min12int3x3 min12int3x4 min12int4 min12int4x1 min12int4x2
min12int4x3 min12int4x4 min16float min16float1 min16float1x1 min16float1x2 min16float1x3
min16float1x4 min16float2 min16float2x1 min16float2x2 min16float2x3 min16float2x4 min16float3
min16float3x1 min16float3x2 min16float3x3 min16float3x4 min16float4 min16float4x1 min16float4x2
min16float4x3 min16float4x4 min16int min16int1 min16int1x1 min16int1x2 min16int1x3 min16int1x4
min16int2 min16int2x1 min16int2x2 min16int2x3 min16int2x4 min16int3 min16int3x1 min16int3x2
min16int3x3 min16int3x4 min16int4 min16int4x1 min16int4x2 min16int4x3 min16int4x4 min16uint
min16uint1 min16uint1x1 min16uint1x2 min16uint1x3 min16uint1x4 min16uint2 min16uint2x1
min16uint2x2 min16uint2x3 min16uint2x4 min16uint3 min16uint3x1 min16uint3x2 min16uint3x3
min16uint3x4 min16uint4 min16uint4x1 min16uint4x2 min16uint4x3 min16uint4x4 sampler std string
structTy uint uint1 uint1x1 uint1x2 uint1x3 uint1x4 uint2 uint2x1 uint2x2 uint2x3 uint2x4 uint3
uint32_t uint32_t1 uint32_t1x1 uint32_t1x2 uint32_t1x3 uint32_t1x4 uint32_t2 uint32_t2x1
uint32_t2x2 uint32_t2x3 uint32_t2x4 uint32_t3 uint32_t3x1 uint32_t3x2 uint32_t3x3 uint32_t3x4
uint32_t4 uint32_t4x1 uint32_t4x2 uint32_t4x3 uint32_t4x4 uint3x1 uint3x2 uint3x3 uint3x4 uint4
uint4x1 uint4x2 uint4x3 uint4x4 uint64_t uint64_t1 uint64_t1x1 uint64_t1x2 uint64_t1x3
uint64_t1x4 uint64_t2 uint64_t2x1 uint64_t2x2 uint64_t2x3 uint64_t2x4 uint64_t3 uint64_t3x1
uint64_t3x2 uint64_t3x3 uint64_t3x4 uint64_t4 uint64_t4x1 uint64_t4x2 uint64_t4x3 uint64_t4x4
uint8_t4_packed vector
""".split())

HLSL_OBJECTS = frozenset("""
BuiltInTriangleIntersectionAttributes ByteAddressBuffer EmptyNodeInput EmptyNodeOutput
EmptyNodeOutputArray GlobalRootSignature LocalRootSignature ProceduralPrimitiveHitGroup
RWByteAddressBuffer RasterizerOrderedByteAddressBuffer RayDesc RaytracingAccelerationStructure
RaytracingPipelineConfig RaytracingPipelineConfig1 RaytracingShaderConfig
SamplerComparisonState SamplerState StateObjectConfig SubobjectToExportsAssociation
TriangleHitGroup center globallycoherent indices payload precise primitives reordercoherent
sample vertices
""".split())

HLSL_FUNCTIONS = (
    ("""
AcceptHitAndEndSearch AddUint64 AllMemoryBarrier AllMemoryBarrierWithGroupSync Barrier
BlendState BuiltInTriangleIntersectionAttributes ByteAddressBuffer CheckAccessFullyMapped
ComputeShader D3DCOLORtoUBYTE4 DepthStencilState DepthStencilView DeviceMemoryBarrier
DeviceMemoryBarrierWithGroupSync DispatchRaysDimensions DispatchRaysIndex DomainShader
EmptyNodeInput EmptyNodeOutput EmptyNodeOutputArray EvaluateAttributeAtSample
EvaluateAttributeCentroid EvaluateAttributeSnapped GeometryIndex GeometryShader
GetAttributeAtVertex GetGroupWaveCount GetGroupWaveIndex GetRemainingRecursionLevels
GetRenderTargetSampleCount GetRenderTargetSamplePosition GlobalRootSignature GroupMemoryBarrier
GroupMemoryBarrierWithGroupSync HitKind HullShader IgnoreHit InstanceID InstanceIndex
InterlockedAdd InterlockedAdd64 InterlockedAnd InterlockedAnd64 InterlockedCompareExchange
InterlockedCompareExchange64 InterlockedCompareExchangeFloatBitwise InterlockedCompareStore
InterlockedCompareStore64 InterlockedCompareStoreFloatBitwise InterlockedExchange
InterlockedExchange64 InterlockedExchangeFloat InterlockedMax InterlockedMax64 InterlockedMin
InterlockedMin64 InterlockedOr InterlockedOr64 InterlockedXor InterlockedXor64 IsHelperLane
LocalRootSignature NonUniformResourceIndex ObjectRayDirection ObjectRayOrigin ObjectToWorld
ObjectToWorld3x4 ObjectToWorld4x3 PixelShader PrimitiveIndex ProceduralPrimitiveHitGroup
Process2DQuadTessFactorsAvg Process2DQuadTessFactorsMax Process2DQuadTessFactorsMin
ProcessIsolineTessFactors ProcessQuadTessFactorsAvg ProcessQuadTessFactorsMax
ProcessQuadTessFactorsMin ProcessTriTessFactorsAvg ProcessTriTessFactorsMax
ProcessTriTessFactorsMin QuadAll QuadAny QuadReadAcrossDiagonal QuadReadAcrossX QuadReadAcrossY
QuadReadLaneAt RWByteAddressBuffer RasterizerOrderedByteAddressBuffer RasterizerState RayDesc
RayFlags RayTCurrent RayTMin RaytracingAccelerationStructure RaytracingPipelineConfig
RaytracingPipelineConfig1 RaytracingShaderConfig RenderTargetView SamplerComparisonState
SamplerState SetMeshOutputCounts StateObjectConfig SubobjectToExportsAssociation Texture
TriangleHitGroup TriangleObjectPosition TriangleObjectPositions VertexShader WaveActiveAllEqual
WaveActiveAllTrue WaveActiveAnyTrue WaveActiveBallot WaveActiveBitAnd WaveActiveBitOr
WaveActiveBitXor WaveActiveCountBits WaveActiveMax WaveActiveMin WaveActiveProduct
WaveActiveSum WaveGetLaneCount WaveGetLaneIndex WaveIsFirstLane WaveMatch WaveMultiPrefixBitAnd
WaveMultiPrefixBitOr WaveMultiPrefixBitXor WaveMultiPrefixCountBits WaveMultiPrefixProduct
WaveMultiPrefixSum WavePrefixCountBits WavePrefixProduct WavePrefixSum WaveReadLaneAt
WaveReadLaneFirst WorldRayDirection WorldRayOrigin WorldToObject WorldToObject3x4
WorldToObject4x3 abort abs acos all and any asdouble asfloat asfloat16 asin asint asint16
asuint asuint16 atan atan2 ceil clamp clip cos cosh countbits cross ddx ddx_coarse ddx_fine ddy
ddy_coarse ddy_fine degrees determinant distance dot dot2add dot4add_i8packed dot4add_u8packed
dst exp exp2 f16tof32 f32tof16 faceforward firstbithigh firstbitlow floor fma fmod frac frexp
fwidth isfinite isinf isnan isnormal ldexp length lerp lit log log10 log2 mad max min modf
msad4 mul normalize or pack_clamp_s8 pack_clamp_u8 pack_s8 pack_u8 pixelfragment pixelshader
pow printf radians rcp reflect refract reversebits round rsqrt saturate select sign sin sincos
sinh smoothstep source_mark sqrt step tan tanh tex1D tex1Dbias tex1Dgrad tex1Dlod tex1Dproj
tex2D tex2Dbias tex2Dgrad tex2Dlod tex2Dproj tex3D tex3Dbias tex3Dgrad tex3Dlod tex3Dproj
texCUBE texCUBEbias texCUBEgrad texCUBElod texCUBEproj texture transpose trunc unpack_s8s16
unpack_s8s32 unpack_u8u16 unpack_u8u32 vertexfragment vertexshader
""", """
*
"""),
)
# HLSL ends.
