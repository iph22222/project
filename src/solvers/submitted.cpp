#include "solvers/submitted.h"
#include "constants.h"
#include "constraints/current_time.h"
#include "constraint.h"

#include <unordered_map>
#include <random>
#include <algorithm>
#include <set>
#include <cmath>

using thudorm::Constraint;
using thudorm::visit;

namespace thudorm {

// Helper: Extract manual assignment constraints
// 辅助函数：从约束条件中提取手动分配的学生-宿舍对应关系
// 该函数会扫描所有约束，找出其中类型为"manual_assign"的约束，
// 以及嵌套在"apply_at_time"约束中且已到执行时间的"manual_assign"约束
static std::unordered_map<StudentId, RoomId>
extract_manual_assignments(const std::vector<Constraint> &constraints) {
  std::unordered_map<StudentId, RoomId> result;  // 存储学生ID到宿舍ID的映射
  
  // 遍历所有约束条件
  visit(constraints, [&](const Constraint &c) {
    // 情况1：直接的手动分配约束
    if (c.factory().identifier() == "manual_assign") {
      // 从约束选项中提取学生ID和宿舍ID
      auto student_id = c.options()["student_id"].get<StudentId>();
      auto room_id = c.options()["room_id"].get<RoomId>();
      result[student_id] = room_id;  // 添加到结果映射中
      
    // 情况2：时间触发的手动分配约束
    } else if (c.factory().identifier() == "apply_at_time") {
      // 获取执行时间和当前时间
      auto execute_year = c.options()["execute_at_year"].get<int>();
      auto current_year = get_current_time(constraints);
      
      // 如果当前时间已到或超过执行时间，处理内部约束
      if (current_year.has_value() && current_year.value() >= execute_year) {
        auto inner = c.options()["inner"];  // 获取内部约束
        auto inner_type = inner["constraint_type"].get<std::string>();
        
        // 如果内部约束是手动分配，提取相关信息
        if (inner_type == "manual_assign") {
          auto value = inner["value"];
          auto student_id = value["student_id"].get<StudentId>();
          auto room_id = value["room_id"].get<RoomId>();
          result[student_id] = room_id;  // 添加到结果映射中
        }
      }
    }
  });
  
  return result;  // 返回所有手动分配的学生-宿舍对应关系
}

// Helper: Extract graduate exceptions
// 从约束列表中提取毕业生异常信息
// 遍历所有约束，查找类型为 "student_settled" 的约束
// 在这些约束中寻找 "graduate_exceptions" 选项
// 每个异常项包含学生ID和毕业年份，将其存储到结果映射中并返回
static std::unordered_map<StudentId, int>
extract_graduate_exceptions(const std::vector<Constraint> &constraints) {
  std::unordered_map<StudentId, int> result;
  visit(constraints, [&](const Constraint &c) {
    if (c.factory().identifier() == "student_settled") {
      for (const auto &exception : c.options()["graduate_exceptions"]) {
        auto student_id = exception["student_id"].get<StudentId>();
        auto graduation_year = exception["graduation_year"].get<int>();
        result[student_id] = graduation_year;
      }
    }
  });
  return result;
}

AssignmentState
SubmittedSolver::solve(const AssignmentState &prev_state,
                       const std::vector<Constraint> &constraints) const {
  // Improved solver with:
  // 1. Manual assignment handling - 处理手动分配
  // 2. Graduate exception handling - 处理毕业例外情况
  // 3. Vacancy rate optimization - 空置率优化
  // 4. Better initial assignment - 更好的初始分配
  // 5. Minimal changes to reduce move penalty - 最小化变动以减少搬迁惩罚

  // 获取当前年份
  auto current_year = get_current_time(constraints);
  // 提取手动分配的学生-房间映射
  auto manual_assignments = extract_manual_assignments(constraints);
  // 提取毕业例外的学生-年份映射
  auto graduate_exceptions = extract_graduate_exceptions(constraints);

  // 快速检查：如果前一状态的惩罚值很低且没有新约束，则尝试最小化修改
  auto compute_penalty = [&](const AssignmentState &st) {
    double sum = 0.0;
    visit(constraints, [&](const Constraint &c) {
      sum += c.factory().calculate_penalty(c.options(), st, constraints);
    });
    return sum;
  };
  
  // 计算前一状态的惩罚值
  double prev_penalty = compute_penalty(prev_state);
  if (prev_penalty < 10.0) {
    // 前一状态已经很好，只需进行最小化修改
    AssignmentState minimal_state = prev_state;
    
    // 只处理关键约束
    // 1. 移除已毕业的学生
    std::vector<StudentId> to_remove;
    for (auto [student_id, student] : prev_state.get_students()) {
      if (current_year.has_value()) {
        auto enrollment_year = student_id / 1000000;  // 从学号中提取入学年份
        auto it = graduate_exceptions.find(student_id);
        // 获取毕业年份：如果学生在例外列表中则使用例外年份，否则按默认年数计算
        const auto graduation_year =
            it != graduate_exceptions.end()
                ? it->second
                : (enrollment_year + DEFAULT_UNDERGRAD_YEARS);
        if (current_year.value() >= graduation_year) {
          auto room = minimal_state.room_of(student_id);
          if (room.has_value()) {
            minimal_state.unassign_student(student_id);  // 从房间中移除学生
          }
        }
      }
    }
    
    // 2. 处理手动分配
    for (const auto &[student_id, room_id] : manual_assignments) {
      if (minimal_state.get_students().find(student_id) != minimal_state.get_students().end()) {
        auto current_room = minimal_state.room_of(student_id);
        // 如果学生当前未分配或分配的房间不符合手动分配要求，则重新分配
        if (!current_room.has_value() || current_room.value() != room_id) {
          minimal_state.assign_room_to_student(student_id, room_id);
        }
      }
    }
    
    // 检查新状态的惩罚值是否仍然可接受
    double new_penalty = compute_penalty(minimal_state);
    if (new_penalty <= prev_penalty + 50.0) {
      return minimal_state;  // 如果惩罚值增加不多，返回最小修改的状态
    }
  }

  // 过滤学生（移除已毕业的学生）
  std::vector<Student> students;
  for (auto [student_id, student] : prev_state.get_students()) {
    if (current_year.has_value()) {
      auto enrollment_year = student_id / 1000000;
      auto it = graduate_exceptions.find(student_id);
      const auto graduation_year =
          it != graduate_exceptions.end()
              ? it->second
              : (enrollment_year + DEFAULT_UNDERGRAD_YEARS);
      if (current_year.value() >= graduation_year) {
        continue; // 已毕业，跳过
      }
    }
    students.push_back(student);  // 添加未毕业的学生
  }

  AssignmentState new_state;

  // 注册房间
  for (auto [room_id, room] : prev_state.get_rooms()) {
    new_state.register_room(room);
  }

  // 注册学生
  for (auto &s : students) {
    new_state.register_student(s);
  }

  // 计算每栋楼的目标空置率
  // 最优策略：略低于目标(5.2%)以最小化总惩罚
  // 目标：5.2%空置率，底线：1.5%空置率
  // 软性惩罚：每低于目标床位10个单位惩罚10
  // 硬性惩罚：每低于底线床位1个单位惩罚50
  // 最佳策略：保持在1.5%至5.2%之间，更接近目标
  std::unordered_map<std::string, int> building_total_beds;
  std::unordered_map<std::string, std::vector<RoomId>> building_rooms;
  for (auto [room_id, room] : prev_state.get_rooms()) {
    building_total_beds[room.building] += STUDENTS_PER_ROOM;  // 统计每栋楼的总床位数
    building_rooms[room.building].push_back(room_id);
  }

  // 详细空置率优化
  // 目标：5.2%空置率，底线：1.5%空置率
  // 软性惩罚：每低于目标1人惩罚10
  // 硬性惩罚：每低于底线1人惩罚50
  // 
  // 关键洞察：我们需要vacant_beds = ceil(total_beds * 0.052)
  // 因此：assigned_students = total_beds - ceil(total_beds * 0.052)
  std::unordered_map<std::string, int> building_target_students;  // 每栋楼的目标学生数
  std::unordered_map<std::string, int> building_min_vacant;       // 每栋楼的最低空置数
  for (const auto &[building, total_beds] : building_total_beds) {
    // 计算精确的目标空置床位数（向上取整以确保安全）
    int target_vacant = std::ceil(total_beds * 0.052);
    int min_vacant = std::ceil(total_beds * 0.015); // 1.5%底线
    
    // 目标学生数 = 总床位数 - 目标空置数
    int target_students = total_beds - target_vacant;
    building_target_students[building] = target_students;
    building_min_vacant[building] = min_vacant;
  }

  // 优先级1：处理手动分配
  std::set<StudentId> assigned_students;  // 已分配的学生集合
  std::set<RoomId> rooms_with_manual;     // 有手动分配的房间集合
  for (const auto &[student_id, room_id] : manual_assignments) {
    if (new_state.get_students().find(student_id) != new_state.get_students().end()) {
      new_state.assign_room_to_student(student_id, room_id);  // 执行手动分配
      assigned_students.insert(student_id);
      rooms_with_manual.insert(room_id);
    }
  }

  // 首先，分析每栋楼的当前状态
  std::unordered_map<std::string, std::vector<StudentId>> building_prev_students;
  for (const auto &s : students) {
    if (assigned_students.count(s.id))
      continue;
    auto prev_room = prev_state.room_of(s.id);
    if (prev_room.has_value()) {
      auto room_it = prev_state.get_rooms().find(prev_room.value());
      if (room_it != prev_state.get_rooms().end()) {
        building_prev_students[room_it->second.building].push_back(s.id);  // 按楼别分组之前住在这间房的学生
      }
    }
  }

  // 优先级2：智能保留 - 保留学生但遵守楼栋目标
  std::unordered_map<std::string, int> building_assigned_count;  // 每栋楼当前分配的学生数
  for (auto [room_id, room] : new_state.get_rooms()) {
    building_assigned_count[room.building] += new_state.students_in_room(room_id).size();
  }

  // 对于每栋楼，决定保留多少现有学生
  std::unordered_map<std::string, int> building_keep_count;
  for (const auto &[building, prev_students] : building_prev_students) {
    int current = building_assigned_count[building];      // 当前已分配学生数
    int target = building_target_students[building];      // 目标学生数
    int can_add = target - current;                       // 还能添加的学生数
    int to_keep = std::min(can_add, (int)prev_students.size());  // 保留的学生数不能超过还能添加的数量
    building_keep_count[building] = to_keep;
  }

  // 根据楼栋配额保留分配
  std::unordered_map<RoomId, std::vector<StudentId>> room_occupancy;  // 房间占用情况
  for (auto [room_id, room] : prev_state.get_rooms()) {
    room_occupancy[room_id] = {};
  }

  // 为每栋楼保留原有分配
  for (const auto &[building, prev_students] : building_prev_students) {
    int kept = 0;
    int quota = building_keep_count[building];  // 此楼的保留配额
    
    for (const auto &student_id : prev_students) {
      if (kept >= quota)  // 如果已达到保留配额则停止
        break;
      
      auto prev_room = prev_state.room_of(student_id);  // 获取学生之前的房间
      if (prev_room.has_value()) {
        auto &vec = room_occupancy[prev_room.value()];
        if (vec.size() < static_cast<size_t>(STUDENTS_PER_ROOM)) {
          // 检查手动分配冲突
          size_t manual_count = 0;
          if (rooms_with_manual.count(prev_room.value())) {
            manual_count = new_state.students_in_room(prev_room.value()).size();
          }
          // 确保房间容量不会超限（考虑已有手动分配）
          if (vec.size() + manual_count < static_cast<size_t>(STUDENTS_PER_ROOM)) {
            vec.push_back(student_id);
            new_state.assign_room_to_student(student_id, prev_room.value());  // 保留原分配
            assigned_students.insert(student_id);
            building_assigned_count[building]++;
            kept++;
          }
        }
      }
    }
  }

  // 优先级3：最优地将未分配学生分配到各楼栋
  std::vector<StudentId> unassigned;  // 未分配的学生列表
  for (const auto &s : students) {
    if (!assigned_students.count(s.id)) {
      unassigned.push_back(s.id);
    }
  }

  // 按楼栋对房间进行分组以便更好地控制
  std::unordered_map<std::string, std::vector<RoomId>> building_available_rooms;
  for (auto [room_id, room] : new_state.get_rooms()) {
    building_available_rooms[room.building].push_back(room_id);
  }

  // 计算每个楼栋还需要多少学生
  std::vector<std::pair<std::string, int>> building_needs;
  for (const auto &[building, target] : building_target_students) {
    int current = building_assigned_count[building];
    int need = target - current;
    if (need > 0) {
      building_needs.push_back({building, need});  // 添加有需求的楼栋及需求数量
    }
  }

  // 按需求数量排序（降序）以按比例填充楼栋
  std::sort(building_needs.begin(), building_needs.end(),
            [](const auto &a, const auto &b) { return a.second > b.second; });

  // 根据楼栋需求分配学生
  size_t unassigned_idx = 0;
  for (const auto &[building, need] : building_needs) {
    int assigned_to_building = 0;
    auto &rooms = building_available_rooms[building];
    
    for (const auto &room_id : rooms) {
      if (unassigned_idx >= unassigned.size() || assigned_to_building >= need)
        break;
      
      size_t current_occupancy = new_state.students_in_room(room_id).size();
      // 在房间未满且还有学生待分配且未超出楼栋需求数的情况下继续分配
      while (current_occupancy < STUDENTS_PER_ROOM && 
             unassigned_idx < unassigned.size() &&
             assigned_to_building < need) {
        new_state.assign_room_to_student(unassigned[unassigned_idx], room_id);
        current_occupancy++;
        assigned_to_building++;
        unassigned_idx++;
      }
    }
    building_assigned_count[building] += assigned_to_building;
  }

  // 最后遍历：如果有剩余未分配学生（很少见），无论如何都给他们分配房间
  // 这可以避免因未分配学生导致的巨大惩罚
  if (unassigned_idx < unassigned.size()) {
    for (const auto &[building, rooms] : building_available_rooms) {
      for (const auto &room_id : rooms) {
        if (unassigned_idx >= unassigned.size())
          break;
        size_t current_occupancy = new_state.students_in_room(room_id).size();
        // 只要房间未满且还有未分配学生就继续分配
        while (current_occupancy < STUDENTS_PER_ROOM && 
               unassigned_idx < unassigned.size()) {
          new_state.assign_room_to_student(unassigned[unassigned_idx], room_id);
          current_occupancy++;
          unassigned_idx++;
        }
      }
      if (unassigned_idx >= unassigned.size())
        break;
    }
  }

  return new_state;  // 返回新的分配状态
}
} // namespace thudorm