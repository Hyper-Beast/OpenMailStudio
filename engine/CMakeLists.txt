# SPDX-License-Identifier: GPL-3.0-only
# OpenMailStudio builds the engine as libraries with the application's toolchain.
# util: byte/CRC/IO primitives. Knows nothing about PST concepts.
add_library(ost2pst_util STATIC
  src/util/workspace.cpp
  src/util/value_spool.cpp
  src/util/crc32.cpp
  src/util/inflate.cpp
  src/util/file_reader.cpp
  src/util/file_writer.cpp
  src/util/directory_pin.cpp
  src/util/sha256.cpp
  src/util/sig.cpp)
target_include_directories(ost2pst_util PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
  target_link_libraries(ost2pst_util PUBLIC bcrypt)
endif()

# ndb: HEADER, ROOT, pages, blocks, allocation maps, B-trees. Format-only layer.
add_library(ost2pst_ndb STATIC
  src/ndb/amap.cpp
  src/ndb/bbt_index.cpp
  src/ndb/block_reader.cpp
  src/ndb/btree.cpp
  src/ndb/crc.cpp
  src/ndb/header.cpp
  src/ndb/ndb_read.cpp
  src/ndb/probe.cpp
  src/ndb/profile.cpp
  src/ndb/root.cpp
  src/ndb/trailer.cpp)
target_link_libraries(ost2pst_ndb PUBLIC ost2pst_util)

# ltp: heap nodes, BTree-on-Heap, property and table contexts. Sits on ndb and knows nothing above it.
add_library(ost2pst_ltp STATIC
  src/ltp/block_heap.cpp
  src/ltp/bth.cpp
  src/ltp/hn.cpp
  src/ltp/hn_block.cpp
  src/ltp/data_tree.cpp
  src/ltp/nid_map.cpp
  src/ltp/subtree_dump.cpp
  src/ltp/name_id.cpp
  src/ltp/node_open.cpp
  src/ltp/node_value.cpp
  src/ltp/pc.cpp
  src/ltp/ltp_read.cpp
  src/ltp/prop_type.cpp
  src/ltp/smq.cpp
  src/ltp/tc.cpp)
target_link_libraries(ost2pst_ltp PUBLIC ost2pst_ndb)

# msg: the folder/message/attachment/FAI model and the completeness report. Sits on ltp and knows nothing
# about how bytes get written to an output file.
add_library(ost2pst_msg STATIC
  src/msg/emit.cpp
  src/msg/inventory.cpp
  src/msg/item_conversion.cpp
  src/msg/mailbox.cpp
  src/msg/node_class.cpp
  src/msg/outcome.cpp
  src/msg/pst_consistency.cpp
  src/msg/subset.cpp)
# msg reaches the writer through the request types in writer/content.h: the extractor hands one folder over
# as values, the writer decides how they become bytes (layer-boundaries.md draws exactly this edge).
target_link_libraries(ost2pst_msg PUBLIC ost2pst_ltp ost2pst_writer)

# writer: allocation, BBT/NBT emission, header CRCs and the required internal objects. It receives
# already-parsed values and never opens a source file (DEVELOPMENT.md).
add_library(ost2pst_writer STATIC
  src/writer/publication.cpp
  src/writer/staging_journal.cpp
  src/writer/staging_manifest.cpp
  src/writer/staging_workspace.cpp
  src/writer/staged_plan.cpp
  src/writer/heap.cpp
  src/writer/nid.cpp
  src/writer/pc.cpp
  src/writer/tc.cpp
  src/writer/store.cpp
  src/writer/content.cpp
  src/writer/empty_pst.cpp)
target_link_libraries(ost2pst_writer PUBLIC ost2pst_ltp)

add_library(ost2pst_cli STATIC src/cli/read_only.cpp)
target_link_libraries(ost2pst_cli PUBLIC ost2pst_msg)

add_library(ost2pst_gui_protocol STATIC src/gui/protocol.cpp)
target_include_directories(ost2pst_gui_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/gui")
add_library(ost2pst_gui_events STATIC src/cli/gui_events.cpp)
target_link_libraries(ost2pst_gui_events PUBLIC ost2pst_gui_protocol ost2pst_util)
add_library(ost2pst_converter STATIC src/cli/ost2pst.cpp src/cli/full_conversion.cpp src/cli/archive.cpp)
target_link_libraries(ost2pst_converter PUBLIC ost2pst_cli ost2pst_gui_events)
target_include_directories(ost2pst_converter PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/cli")
add_library(OST2PST::Converter ALIAS ost2pst_converter)
if(WIN32)
  target_link_libraries(ost2pst_cli PUBLIC psapi)
  target_link_libraries(ost2pst_converter PRIVATE ole32)
endif()
