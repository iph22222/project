#include "constraints/custom_constraint.h"
#include "schema.h"

namespace thudorm {

static std::unique_ptr<Schema> g_schema = SchemaDict::make(
    "Custom Constraint", "Example custom constraint", "penalty",
    std::make_unique<SchemaNumber>("Penalty", "Penalty for violating the constraint"),
    "example_option",
    std::make_unique<SchemaString>("Example Option", "Example option for the constraint"));

double CustomConstraintFactory::calculate_penalty(
    const Value &constraint_options, const AssignmentState &state,
    const std::vector<Constraint> &all_constraints) const {
  // 实现约束的惩罚计算逻辑
  // 例如：检查每个房间的学生人数是否符合要求
  double penalty = constraint_options["penalty"].get<double>();
  double total_penalty = 0.0;
  
  // 示例：简单的房间人数检查
  for (auto [room_id, room] : state.get_rooms()) {
    auto students = state.students_in_room(room_id);
    if (students.size() > 4) { // 假设每个房间最多4人
      total_penalty += penalty * (students.size() - 4);
    }
  }
  
  return total_penalty;
}

const Schema &CustomConstraintFactory::options_schema() const noexcept {
  return *g_schema;
}

Value CustomConstraintFactory::defaults() const noexcept {
  return Value{
    {"penalty", 100.0},
    {"example_option", "default_value"}
  };
}

std::vector<Constraint> CustomConstraintFactory::step(
    const Value &constraint_options, const AssignmentState &state,
    const std::vector<Constraint> &all_constraints) const noexcept {
  // 实现约束的步进逻辑（如年份递进时的更新）
  // 示例：简单返回当前约束
  return {from_options(constraint_options)};
}

} // namespace thudorm