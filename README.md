# LoveNest98

在一台真正的PC-9821(模拟器)上运行PC-98风格的AVG游戏*爱之巢~V0.098*.

包含从游戏入场到第一次回到标题界面的一周目完整流程,全部装在一张1.23MB软盘内.

由DeepSeek V4.1 Flash制作.

## 编译与启动

对于软盘镜像的创建,格式化,挂载,此处不再赘述,参见[Neko Project 21/W](https://simk98.github.io/np21w/)的文档.

构建需要`Open Watcom V2`,`Python 3`,`ffmpeg`，以及本目录上一级的 `98Bridge`.`compile_scene.py`的缺字回退字形取自 `C:\Windows\Fonts\simsun.ttc`.

完整重建:

```bat
python tools\build_story_assets.py
python tools\compile_scene.py
python tools\midi_to_bgm.py
python tools\build_sfx_samples.py
build.bat
```

写入已有的 FAT 软盘镜像(以`imgs\lovenest.d88` 为例):

```bat
python tools\install_to_d88.py ..\imgs\lovenest.d88
```

(当然,你也可以让agent帮你完成这一切.)

启动NP21/W并挂载镜像,以FreeDOS(98)引导.进入DOS后切换至软盘盘符再运行程序:

```bat
B:
LOVENEST
```

模拟器需启用PC-9801-86兼容音源(OPNA与86-PCM),否则BGM或采样音效可能无声.

## 游戏操作

按ESC退出并返回DOS.对于选项,按1或2来选择.其它时候,按除ESC外的任意键均可.

## 致谢

制作过程中使用/参考了如下的第三方程序:

- [Neko Project 21/W](https://simk98.github.io/np21w/),PC-98模拟器.

- [FreeDOS(98)](https://github.com/lpproj/fdkernel),适用于PC-98的FreeDOS系统.

- [ReC98](https://github.com/nmlgc/ReC98/),PC-98程序的参考实现.

- [98Bridge](https://github.com/NullMagic2/98Bridge),用于向软盘镜像写入文件.

- [Open Watcom V2](https://github.com/open-watcom/open-watcom-v2),用于编译程序.

- [GCSlayer](https://github.com/redleaf1221/GCSlayer),(我谢我自己环节),用于解包原始游戏获取素材.

- [MuScriptor](https://github.com/muscriptor/muscriptor),用于扒谱.

- [WaveTone](https://github.com/muscriptor/muscriptor),用于扒谱.

- 当然,还有原游戏[爱之巢~V0.098](https://store.steampowered.com/app/5184600/Love_Nest_V0098).

## LICENSE

除资源文件外,适用AGPL-3.0.
