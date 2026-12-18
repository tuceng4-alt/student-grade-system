/*
 * student.h —— 核心数据结构与增删改查
 *
 * 数据集（Database）用动态数组保存学生，课程列表是数据集的一部分，
 * 因此同一套程序既能管理“多门课程”的成绩，也能管理“同一门课的多次考试”
 * （例如 UCI 数据集的 G1/G2/G3，此时 temporal = 1）。
 */
#ifndef SMS_STUDENT_H
#define SMS_STUDENT_H

#define MAX_COURSES     12
#define ID_LEN          24
#define NAME_LEN        48
#define GENDER_LEN      8
#define CLASS_LEN       48
#define COURSE_NAME_LEN 48
#define SOURCE_LEN      160
#define PATH_LEN        512

#define SCORE_NONE  (-1.0)   /* 成绩缺失 */
#define ATTR_NONE   (-1)     /* 属性缺失 */

typedef struct {
    char   id[ID_LEN];               /* 学号，唯一 */
    char   name[NAME_LEN];
    char   gender[GENDER_LEN];       /* 男 / 女 / 空 */
    char   class_name[CLASS_LEN];
    int    absences;                 /* 缺勤次数，ATTR_NONE 表示未知 */
    int    studytime;                /* 每周学习时长等级 1~4（同 UCI 定义） */
    int    failures;                 /* 历史挂科次数 */
    double scores[MAX_COURSES];      /* 各科成绩，SCORE_NONE 表示缺失 */
} Student;

typedef struct {
    Student *items;
    int      count;
    int      capacity;

    int      course_count;
    char     courses[MAX_COURSES][COURSE_NAME_LEN];

    double   full_mark;   /* 满分：100 或 20 等 */
    double   pass_ratio;      /* 及格线占满分的比例，默认 0.6 */
    double   excellent_ratio; /* 优秀线占满分的比例，默认 0.9 */
    int      temporal;    /* 1 = 各“课程”其实是按时间先后的多次考试 */
    char     source[SOURCE_LEN];  /* 数据来源说明 */
    char     path[PATH_LEN];      /* 当前文件路径 */
    int      dirty;               /* 有未保存的修改 */
} Database;

/* 排序依据 */
typedef enum { SORT_AVERAGE = 0, SORT_COURSE, SORT_ID, SORT_NAME } SortKey;

/* 返回码 */
enum { DB_OK = 0, DB_ERR_DUP = -1, DB_ERR_MEM = -2, DB_ERR_FULL = -3, DB_ERR_ARG = -4 };

void db_init(Database *db);
void db_free(Database *db);
void db_clear(Database *db);              /* 清空学生与课程，保留设置 */

void student_init(Student *s);            /* 所有成绩/属性置为“缺失” */

int  db_add(Database *db, const Student *s);
int  db_remove_at(Database *db, int index);
int  db_find_by_id(const Database *db, const char *id);
/* 按姓名或学号子串模糊查找，返回找到的数量，下标写入 out */
int  db_search(const Database *db, const char *keyword, int *out, int max);
int  db_filter_class(const Database *db, const char *class_name, int *out, int max);

/* 课程管理 */
int  db_add_course(Database *db, const char *name);
int  db_rename_course(Database *db, int course, const char *name);
int  db_remove_course(Database *db, int course);

/* 成绩计算：均分与总分基于“有效成绩”（缺失不计） */
int    student_valid_count(const Database *db, const Student *s);
double student_total(const Database *db, const Student *s);
double student_average(const Database *db, const Student *s);     /* 原始分，无成绩返回 SCORE_NONE */
double student_average_pct(const Database *db, const Student *s); /* 百分制 */

/* 生成排序后的下标数组（不改变数据在文件中的顺序） */
void db_sorted_indices(const Database *db, SortKey key, int course, int desc, int *out);

/* 计算每个学生按平均分的名次（并列同名次：1,2,2,4），out 长度为 count；无成绩者为 0 */
void db_compute_ranks(const Database *db, int *out);

/* 及格线与优秀线（满分 × 比例，默认 60% / 90%，可在数据文件 #meta 行中修改） */
double db_pass_line(const Database *db);
double db_excellent_line(const Database *db);

/* 收集所有不重复的班级名，返回数量 */
int db_class_names(const Database *db, char names[][CLASS_LEN], int max);

#endif
