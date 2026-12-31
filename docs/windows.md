# Windows x64 本机演示包

先完整解压到可写目录。双击 Start-SQLite.cmd，选「离线演示」即可浏览六个页面。在实时检测页，选图像源「NEU 钢材缺陷集」并点击「开始检测」。模拟压测页的测试集下拉框也有这个选项。未装实验资源时仍可使用内置轴承探针。

需要实际入库时，回到登录页创建首个管理员。若该电脑已初始化过，请使用原账号。SQLite 数据在当前用户本地应用数据目录下的 DefectInspection 文件夹中，移动程序不会清空数据库。文件夹回放只存图片路径，归档复核前请保留图片的原位置。生产 MySQL 入口为 Start-MySQL.cmd，需另外配置数据库连接并导入 sql/schema.sql。不要把测试图片导入生产库。

附带的模型和数据仅用于本机实验。来源、类别及测试限制见 neu.md。results 目录包含实测汇总和图表。压缩包未包含个人账号、数据库或课程材料。请勿将含第三方样本的本机包发布到公共仓库。

程序使用 Qt 5.12.11、OpenCV 4.12.0、ONNX Runtime 1.23.2 CPU 和 MySQL 客户端 8.0.43。源码与构建方法见 [项目仓库](https://github.com/leleLA2426/industrial-defect-inspection)。重新打包时先部署 Release 依赖，在 build/sdk 下准备脚本列出的第三方声明文件，QT_SRC 指向 Qt 源码目录。运行 tools/package_windows.ps1，传入 -VCRuntime 指向 MSVC x64 CRT 目录，-WithNeu 仅在已准备数据且需本机演示时使用。
