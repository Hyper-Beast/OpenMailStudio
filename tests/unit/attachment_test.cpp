#include "../../src/msg/recovery_check.h"
#include "test_support.h"

using namespace openmailstudio::msg;

int main() {
    SubsetMessage item;
    item.pc_read = item.subnodes_complete = true;
    auto& a = item.attachments.emplace_back();
    a.pc_read = true;
    a.row_id = 0x25;
    a.subnode_nid = a.row_id;
    a.row_values = {{0x67f20003, 0x67f2, 3, true, {0x25, 0, 0, 0}},
                    {0x3704001f, 0x3704, 0x1f, true, {'x', 0}}};
    a.values = {{0x37050003, 0x3705, 3, true, {1, 0, 0, 0}}};
    TEST_CHECK(!complete_recovery_message(item));
    a.values.push_back({0x37010102, 0x3701, 0x0102, false, {}});
    TEST_CHECK(!complete_recovery_message(item));
    a.values.back().absent = true;
    TEST_CHECK(complete_recovery_message(item));
    a.row_values.front().bytes.front() = 0x45;
    TEST_CHECK(!complete_recovery_message(item));
    a.row_values.front().bytes.front() = 0x25;
    a.subnode_nid = 0x45;
    TEST_CHECK(!complete_recovery_message(item));
    a.subnode_nid = a.row_id;
    a.pc_read = false;
    TEST_CHECK(!complete_recovery_message(item));
    a.pc_read = true;
    a.values.front().bytes[0] = 6;
    TEST_CHECK(!complete_recovery_message(item));
    a.values.front().bytes[0] = 5;
    TEST_CHECK(!complete_recovery_message(item));

    TEST_CHECK(attachment_projection(false, a.row_values, 0x3704).from_row);
    TEST_CHECK(!attachment_projection(true, a.row_values, 0x3704).from_row);
    TEST_CHECK(!attachment_projection(false, a.row_values, 0x3701).from_row);
    auto& cell = a.row_values.back();
    cell.readable = false;
    TEST_CHECK(!attachment_projection(false, a.row_values, 0x3704).from_row);
    cell.readable = true;
    cell.prop_type = 0x001e;
    cell.tag = 0x3704001e;
    TEST_CHECK(!attachment_projection(false, a.row_values, 0x3704).from_row);
    cell.prop_type = 0x001f;
    cell.tag = 0x3704001f;
    cell.bytes.pop_back();
    TEST_CHECK(!attachment_projection(false, a.row_values, 0x3704).from_row);
    cell.bytes.push_back(0);
    a.row_values.push_back(cell);
    TEST_CHECK(!attachment_projection(false, a.row_values, 0x3704).from_row);
    return openmailstudio::test::finish("attachment_test");
}
