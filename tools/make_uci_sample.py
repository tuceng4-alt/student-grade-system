#!/usr/bin/env python3
"""生成 tests/uci_format_sample.csv：与 UCI student-mat.csv 完全相同的格式
（分号分隔、33 列、字符串带引号、G1/G2 带引号、G3 不带引号），
但数值是构造的测试值，不是真实记录。真实数据请从 UCI 下载。"""
import random

random.seed(42)
HEADER = ("school;sex;age;address;famsize;Pstatus;Medu;Fedu;Mjob;Fjob;reason;guardian;traveltime;"
          "studytime;failures;schoolsup;famsup;paid;activities;nursery;higher;internet;romantic;"
          "famrel;freetime;goout;Dalc;Walc;health;absences;G1;G2;G3")
JOBS = ["teacher", "health", "services", "at_home", "other"]


def q(s):
    return f'"{s}"'


def row(i):
    school = "GP" if i < 22 else "MS"
    sex = random.choice("FM")
    study = random.randint(1, 4)
    failures = random.choice([0, 0, 0, 1, 2])
    absences = random.choice([0, 0, 2, 4, 6, 10, 16])
    g1 = max(0, min(20, round(10 + 1.2 * study - 2 * failures + random.gauss(0, 2.5))))
    g2 = max(0, min(20, round(g1 + random.gauss(0, 1.5))))
    g3 = max(0, min(20, round(g2 + random.gauss(0, 1.2))))
    if i == 5:   # 期末为 0（原始数据中也存在这种情况，通常表示缺考）
        g3 = 0
    fields = [q(school), q(sex), str(random.randint(15, 19)), q("U"), q("GT3"), q("T"),
              str(random.randint(0, 4)), str(random.randint(0, 4)), q(random.choice(JOBS)),
              q(random.choice(JOBS)), q("course"), q("mother"), str(random.randint(1, 4)),
              str(study), str(failures), q("no"), q("yes"), q("no"), q("yes"), q("yes"), q("yes"),
              q("yes"), q("no"), str(random.randint(1, 5)), str(random.randint(1, 5)),
              str(random.randint(1, 5)), str(random.randint(1, 5)), str(random.randint(1, 5)),
              str(random.randint(1, 5)), str(absences), q(g1), q(g2), str(g3)]
    return ";".join(fields)


with open("tests/uci_format_sample.csv", "w", newline="") as f:
    f.write(HEADER + "\n")
    for i in range(30):
        f.write(row(i) + "\n")
print("已生成 tests/uci_format_sample.csv（30 行，格式样例）")
