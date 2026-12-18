#!/usr/bin/env python3
"""生成演示数据 data/demo.csv（可选工具，主程序不依赖 Python）。

数据为随机生成，姓名均为虚构，仅用于演示界面与功能；
真实数据请使用 UCI Student Performance 数据集（见 README）。
用固定随机种子，保证每次生成的结果一致。
"""
import random
import sys

random.seed(20261205)

SURNAMES = "王李张刘陈杨黄赵吴周徐孙马朱胡郭何林高罗郑梁谢宋唐"
GIVEN = ["子涵", "浩然", "雨桐", "思远", "欣怡", "宇航", "梓萱", "俊杰", "诗琪", "明轩",
         "可馨", "天佑", "若曦", "嘉豪", "语嫣", "博文", "佳琪", "晨阳", "梦瑶", "志强",
         "静怡", "文博", "雅婷", "子墨", "一诺", "皓轩", "芷若", "家乐", "心悦", "泽宇"]
COURSES = ["高等数学", "C语言程序设计", "大学英语", "数字电路", "模拟电子技术"]
# 各课程难度（均分偏移）与对能力的敏感度
OFFSET = [-4, 2, 3, -1, -6]
WEIGHT = [11, 10, 6, 9, 11]


def clip(v, lo, hi):
    return max(lo, min(hi, v))


def main(path):
    rows = []
    used = set()
    for i in range(40):
        cls = "计科1班" if i < 20 else "计科2班"
        while True:
            name = random.choice(SURNAMES) + random.choice(GIVEN)
            if name not in used:
                used.add(name)
                break
        gender = random.choice(["男", "女"])
        ability = random.gauss(0, 1) + (0.15 if cls == "计科1班" else -0.15)
        study = int(clip(round(2.5 + 0.8 * ability + random.gauss(0, 0.7)), 1, 4))
        absences = int(clip(round(4 - 2.5 * ability + random.gauss(0, 2.5)), 0, 30))
        failures = 0 if ability > -0.8 else random.choice([0, 1, 1, 2])
        scores = []
        for c in range(len(COURSES)):
            s = 74 + OFFSET[c] + WEIGHT[c] * ability + random.gauss(0, 6)
            scores.append(str(int(clip(round(s), 0, 100))))
        rows.append([f"2024{i + 1:03d}", name, gender, cls, str(absences), str(study), str(failures)] + scores)
    # 留两个缺失成绩，演示“缺失”的显示与统计处理
    rows[7][7 + 2] = ""
    rows[31][7 + 4] = ""
    with open(path, "w", encoding="utf-8-sig", newline="") as f:
        f.write("#meta,full_mark=100,temporal=0,source=演示数据（程序随机生成，姓名均为虚构）\r\n")
        f.write(",".join(["学号", "姓名", "性别", "班级", "缺勤", "学习时长等级", "历史挂科"] + COURSES) + "\r\n")
        for r in rows:
            f.write(",".join(r) + "\r\n")
    print(f"已生成 {path}：{len(rows)} 名学生")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "data/demo.csv")
