# 数据说明

- `demo.csv`：演示数据，由 `tools/gen_demo.py` 用固定随机种子生成，40 名学生、5 门课程，姓名均为虚构。用于熟悉界面和功能。
- 真实数据：请从 UCI 机器学习库下载 Student Performance 数据集
  <https://archive.ics.uci.edu/dataset/320/student+performance>（CC BY 4.0），
  解压后用菜单“数据导入导出 → 导入 UCI 真实数据集”或命令
  `sms --import-uci student-mat.csv --save data/uci_mat.csv` 导入。
- 自己的数据：按 README 中的“数据文件格式”整理成 CSV（可以在 Excel 里编辑后另存为“CSV UTF-8”）。
