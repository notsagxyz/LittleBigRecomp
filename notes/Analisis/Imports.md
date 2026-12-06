---
tags: [analisis, imports]
---
# Imports reales del EBOOT (332 funciones, 37 librerías)

Volver a [[EBOOT]]. Generado con `tools/elfinfo.pl` a partir del ELF descifrado. Los nombres salen de las tablas HLE de PPSSPP; NID = id de 32 bits.

Prioridad: **P0** = necesaria para el primer frame, **P1** = juego completo, **P2** = stub (red/online, PSN, DRM; hoy muertos).

## IoFileMgrForUser (23 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x06a70004` | `0x08BA655C` | sceIoMkdir |
| `0x54f5fb11` | `0x08BA6564` | sceIoDevctl |
| `0x6a638d83` | `0x08BA656C` | sceIoRead |
| `0x71b19e77` | `0x08BA6574` | sceIoLseekAsync |
| `0x810c4bc3` | `0x08BA657C` | sceIoClose |
| `0x89aa9906` | `0x08BA6584` | sceIoOpenAsync |
| `0xa0b5a7c2` | `0x08BA658C` | sceIoReadAsync |
| `0xace946e8` | `0x08BA6594` | sceIoGetstat |
| `0xb29ddf9c` | `0x08BA659C` | sceIoDopen |
| `0xe3eb004c` | `0x08BA65A4` | sceIoDread |
| `0x0facab19` | `0x08BA65AC` | sceIoWriteAsync |
| `0xe95a012b` | `0x08BA65B4` | sceIoIoctlAsync |
| `0xeb092469` | `0x08BA65BC` | sceIoDclose |
| `0xf27a9c51` | `0x08BA65C4` | sceIoRemove |
| `0xff5940b6` | `0x08BA65CC` | sceIoCloseAsync |
| `0x109f50bc` | `0x08BA65D4` | sceIoOpen |
| `0x1117c65f` | `0x08BA65DC` | sceIoRmdir |
| `0x27eb27b8` | `0x08BA65E4` | sceIoLseek |
| `0x35dbd746` | `0x08BA65EC` | sceIoWaitAsyncCB |
| `0xb293727f` | `0x08BA65F4` | sceIoChangeAsyncPriority |
| `0x3251ea56` | `0x08BA65FC` | sceIoPollAsync |
| `0x42ec03ac` | `0x08BA6604` | sceIoWrite |
| `0x779103a0` | `0x08BA660C` | sceIoRename |

## Kernel_Library (4 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x092968f4` | `0x08BA6614` | sceKernelCpuSuspendIntr |
| `0x5f10d406` | `0x08BA661C` | sceKernelCpuResumeIntr |
| `0xb55249d2` | `0x08BA6624` | sceKernelIsCpuIntrEnable |
| `0x3b84732d` | `0x08BA662C` | sceKernelCpuResumeIntrWithSync |

## LoadExecForUser (2 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x05572a5f` | `0x08BA6634` | sceKernelExitGame |
| `0x4ac57943` | `0x08BA663C` | sceKernelRegisterExitCallback |

## ModuleMgrForUser (8 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x2e0911aa` | `0x08BA6644` | sceKernelUnloadModule |
| `0xd1ff982a` | `0x08BA664C` | sceKernelStopModule |
| `0xd8b73127` | `0x08BA6654` | sceKernelGetModuleIdByAddress |
| `0xf2d8d1b4` | `0x08BA665C` | sceKernelLoadModuleNpDrm |
| `0x50f0c1ec` | `0x08BA6664` | sceKernelStartModule |
| `0x977de386` | `0x08BA666C` | sceKernelLoadModule |
| `0xf0a26395` | `0x08BA6674` | sceKernelGetModuleId |
| `0x8f2df740` | `0x08BA667C` | sceKernelStopUnloadSelfModuleWithStatus |

## SysMemUserForUser (11 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0xf919f628` | `0x08BA669C` | sceKernelTotalFreeMemSize |
| `0xfe707fdf` | `0x08BA66A4` | sceKernelAllocMemoryBlock |
| `0x50f61d8a` | `0x08BA66AC` | sceKernelFreeMemoryBlock |
| `0x91de343c` | `0x08BA66B4` | sceKernelSetCompiledSdkVersion500_505 |
| `0xa291f107` | `0x08BA66BC` | sceKernelMaxFreeMemSize |
| `0xdb83a952` | `0x08BA66C4` | sceKernelGetMemoryBlockAddr |
| `0xf77d77cb` | `0x08BA66CC` | sceKernelSetCompilerVersion |
| `0x13a5abef` | `0x08BA66D4` | sceKernelPrintf |
| `0x237dbd4f` | `0x08BA66DC` | sceKernelAllocPartitionMemory |
| `0x9d9a5ba1` | `0x08BA66E4` | sceKernelGetBlockHeadAddr |
| `0xb6d61d02` | `0x08BA66EC` | sceKernelFreePartitionMemory |

## ThreadManForUser (49 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0xc07bb470` | `0x08BA66F4` | sceKernelCreateFpl |
| `0xc11ba8c4` | `0x08BA66FC` | sceKernelNotifyCallback |
| `0xc8cd158c` | `0x08BA6704` | sceKernelUSec2SysClockWide |
| `0xceadeb47` | `0x08BA670C` | sceKernelDelayThread |
| `0xd6da4ba1` | `0x08BA6714` | sceKernelCreateSema |
| `0xd979e9bf` | `0x08BA671C` | sceKernelAllocateFpl |
| `0xdb738f35` | `0x08BA6724` | sceKernelGetSystemTime |
| `0xe1619d7c` | `0x08BA672C` | sceKernelSysClock2USecWide |
| `0xe81caf8f` | `0x08BA6734` | sceKernelCreateCallback |
| `0xea748e31` | `0x08BA673C` | sceKernelChangeCurrentThreadAttr |
| `0xed1410e0` | `0x08BA6744` | sceKernelDeleteFpl |
| `0xedba5844` | `0x08BA674C` | sceKernelDeleteCallback |
| `0xf475845d` | `0x08BA6754` | sceKernelStartThread |
| `0xf6414a71` | `0x08BA675C` | sceKernelFreeFpl |
| `0xf8170fbe` | `0x08BA6764` | sceKernelDeleteMutex |
| `0x278c0df5` | `0x08BA676C` | sceKernelWaitThreadEnd |
| `0x27e22ec2` | `0x08BA6774` | sceKernelResumeDispatchThread |
| `0x28b6489c` | `0x08BA677C` | sceKernelDeleteSema |
| `0x293b45b8` | `0x08BA6784` | sceKernelGetThreadId |
| `0x349d6d6c` | `0x08BA678C` | sceKernelCheckCallback |
| `0x369ed59d` | `0x08BA6794` | sceKernelGetSystemTimeLow |
| `0x383f7bcc` | `0x08BA679C` | sceKernelTerminateDeleteThread |
| `0x3ad58b8c` | `0x08BA67A4` | sceKernelSuspendDispatchThread |
| `0x3f53e640` | `0x08BA67AC` | sceKernelSignalSema |
| `0x446d8de6` | `0x08BA67B4` | sceKernelCreateThread |
| `0x4e3a1105` | `0x08BA67BC` | sceKernelWaitSema |
| `0x58b1f937` | `0x08BA67C4` | sceKernelPollSema |
| `0x68da9e36` | `0x08BA67CC` | sceKernelDelayThreadCB |
| `0x6b30100f` | `0x08BA67D4` | sceKernelUnlockMutex |
| `0x6d212bac` | `0x08BA67DC` | sceKernelWaitSemaCB |
| `0x71bc9871` | `0x08BA67E4` | sceKernelChangeThreadPriority |
| `0x809ce29b` | `0x08BA67EC` | sceKernelExitDeleteThread |
| `0x82bc5777` | `0x08BA67F4` | sceKernelGetSystemTimeWide |
| `0x840e8133` | `0x08BA67FC` | sceKernelWaitThreadEndCB |
| `0x17c1684e` | `0x08BA6804` | sceKernelReferThreadStatus |
| `0x8ffdf9a2` | `0x08BA680C` | sceKernelCancelSema |
| `0x912354a7` | `0x08BA6814` | sceKernelRotateThreadReadyQueue |
| `0x94aa61ee` | `0x08BA681C` | sceKernelGetThreadCurrentPriority |
| `0x9fa03cd3` | `0x08BA6824` | sceKernelDeleteThread |
| `0xaa73c935` | `0x08BA682C` | sceKernelExitThread |
| `0xb011b11f` | `0x08BA6834` | sceKernelLockMutex |
| `0xb7d098c6` | `0x08BA683C` | sceKernelCreateMutex |
| `0xba6b92e2` | `0x08BA6844` | sceKernelSysClock2USec |
| `0x1fb15a32` | `0x08BA684C` | sceKernelSetEventFlag |
| `0xef9e4c70` | `0x08BA6854` | sceKernelDeleteEventFlag |
| `0x402fcf22` | `0x08BA685C` | sceKernelWaitEventFlag |
| `0x0ddcd2c9` | `0x08BA6864` | sceKernelTryLockMutex |
| `0x55c20a00` | `0x08BA686C` | sceKernelCreateEventFlag |
| `0x812346e4` | `0x08BA6874` | sceKernelClearEventFlag |

## UtilsForUser (4 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x79d1c3fa` | `0x08BA687C` | sceKernelDcacheWritebackAll |
| `0x71ec4271` | `0x08BA6884` | sceKernelLibcGettimeofday |
| `0x91e4f6a7` | `0x08BA688C` | sceKernelLibcClock |
| `0x27cc57f0` | `0x08BA6894` | sceKernelLibcTime |

## sceSuspendForUser (5 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x090ccb3f` | `0x08BA6E6C` | sceKernelPowerTick |
| `0x3aee7261` | `0x08BA6E74` | sceKernelPowerUnlock |
| `0x3e0271d3` | `0x08BA6E7C` | sceKernelVolatileMemLock |
| `0xa569e425` | `0x08BA6E84` | sceKernelVolatileMemUnlock |
| `0xeadb1bd7` | `0x08BA6E8C` | sceKernelPowerLock |

## sceDisplay (4 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x0e20f177` | `0x08BA6994` | sceDisplaySetMode |
| `0x289d82fe` | `0x08BA699C` | sceDisplaySetFrameBuf |
| `0x984c27e7` | `0x08BA69A4` | sceDisplayWaitVblankStart |
| `0x9c6eaad7` | `0x08BA69AC` | sceDisplayGetVcount |

## sceCtrl (2 funciones) · P1

| NID | Stub | Función |
|---|---|---|
| `0x1f4011e6` | `0x08BA6984` | sceCtrlSetSamplingMode |
| `0x1f803938` | `0x08BA698C` | sceCtrlReadBufferPositive |

## sceGe_user (12 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x03444eb4` | `0x08BA69B4` | sceGeListSync |
| `0x05db22ce` | `0x08BA69BC` | sceGeUnsetCallback |
| `0x1c0d95a6` | `0x08BA69C4` | sceGeListEnQueueHead |
| `0x1f6752ad` | `0x08BA69CC` | sceGeEdramGetSize |
| `0x4c06e472` | `0x08BA69D4` | sceGeContinue |
| `0xa4fc06a4` | `0x08BA69DC` | sceGeSetCallback |
| `0xab49e76a` | `0x08BA69E4` | sceGeListEnQueue |
| `0xb287bd61` | `0x08BA69EC` | sceGeDrawSync |
| `0xb448ec0d` | `0x08BA69F4` | sceGeBreak |
| `0xb77905ea` | `0x08BA69FC` | sceGeEdramSetAddrTranslation |
| `0xe0d68148` | `0x08BA6A04` | sceGeListUpdateStallAddr |
| `0xe47e40e4` | `0x08BA6A0C` | sceGeEdramGetAddr |

## scePower (2 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x04b7766e` | `0x08BA6D44` | scePowerRegisterCallback |
| `0xebd177d6` | `0x08BA6D4C` | scePowerSetClockFrequency350 |

## sceUtility (27 funciones) · P1

| NID | Stub | Función |
|---|---|---|
| `0x16d02af0` | `0x08BA6EC4` | sceUtilityNpSigninInitStart |
| `0x2a2b3de0` | `0x08BA6ECC` | sceUtilityLoadModule |
| `0x2ad8e239` | `0x08BA6ED4` | sceUtilityMsgDialogInitStart |
| `0x34b78343` | `0x08BA6EDC` | sceUtilityGetSystemParamString |
| `0x3dfaeba9` | `0x08BA6EE4` | sceUtilityOskShutdownStart |
| `0x434d4b3a` | `0x08BA6EEC` | sceUtilityGetNetParam |
| `0x4928bd96` | `0x08BA6EF4` | sceUtilityMsgDialogAbort |
| `0x4b85c861` | `0x08BA6EFC` | sceUtilityOskUpdate |
| `0x4db1e739` | `0x08BA6F04` | sceUtilityNetconfInitStart |
| `0x4fed24d8` | `0x08BA6F0C` | sceUtilityGetNetParamLatestID |
| `0x50c4cd57` | `0x08BA6F14` | sceUtilitySavedataInitStart |
| `0x6332aa39` | `0x08BA6F1C` | sceUtilityNetconfGetStatus |
| `0x67af3428` | `0x08BA6F24` | sceUtilityMsgDialogShutdownStart |
| `0x86abdb1b` | `0x08BA6F2C` | sceUtilityNpSigninGetStatus |
| `0x8874dbe0` | `0x08BA6F34` | sceUtilitySavedataGetStatus |
| `0x91e70e35` | `0x08BA6F3C` | sceUtilityNetconfUpdate |
| `0x95fc253b` | `0x08BA6F44` | sceUtilityMsgDialogUpdate |
| `0x9790b33c` | `0x08BA6F4C` | sceUtilitySavedataShutdownStart |
| `0x9a1c91d7` | `0x08BA6F54` | sceUtilityMsgDialogGetStatus |
| `0xa5da2406` | `0x08BA6F5C` | sceUtilityGetSystemParamInt |
| `0xd4b95ffb` | `0x08BA6F64` | sceUtilitySavedataUpdate |
| `0xe19c97d6` | `0x08BA6F6C` | sceUtilityNpSigninShutdownStart |
| `0xe49bfe92` | `0x08BA6F74` | sceUtilityUnloadModule |
| `0xf3f76017` | `0x08BA6F7C` | sceUtilityOskGetStatus |
| `0xf3fbc572` | `0x08BA6F84` | sceUtilityNpSigninUpdate |
| `0xf6269b82` | `0x08BA6F8C` | sceUtilityOskInitStart |
| `0xf88155f6` | `0x08BA6F94` | sceUtilityNetconfShutdownStart |

## sceImpose (2 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x24fd7bcf` | `0x08BA6AEC` | sceImposeGetLanguageMode |
| `0x36aa6e91` | `0x08BA6AF4` | sceImposeSetLanguageMode |

## sceUmdUser (6 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x46ebb729` | `0x08BA6E94` | sceUmdCheckMedium |
| `0x6b4a146c` | `0x08BA6E9C` | sceUmdGetDriveStat |
| `0x8ef08fce` | `0x08BA6EA4` | sceUmdWaitDriveStat |
| `0xaee7404d` | `0x08BA6EAC` | sceUmdRegisterUMDCallBack |
| `0xbd2bde07` | `0x08BA6EB4` | sceUmdUnRegisterUMDCallBack |
| `0xc6183d47` | `0x08BA6EBC` | sceUmdActivate |

## sceRtc (3 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x1909c99b` | `0x08BA6D6C` | sceRtcSetTime64_t |
| `0x4cfa57b0` | `0x08BA6D74` | sceRtcGetCurrentClock |
| `0xe1c93e47` | `0x08BA6D7C` | sceRtcGetTime64_t |

## sceAudio (14 funciones) · P1

| NID | Stub | Función |
|---|---|---|
| `0x01562ba3` | `0x08BA6914` | sceAudioOutput2Reserve |
| `0x2d53f36e` | `0x08BA691C` | sceAudioOutput2OutputBlocking |
| `0x43196845` | `0x08BA6924` | sceAudioOutput2Release |
| `0x63f2889c` | `0x08BA692C` | sceAudioOutput2ChangeLength |
| `0x136caf51` | `0x08BA6934` | sceAudioOutputBlocking |
| `0x13f592bc` | `0x08BA693C` | sceAudioOutputPannedBlocking |
| `0x5ec81c55` | `0x08BA6944` | sceAudioChReserve |
| `0x6fc46853` | `0x08BA694C` | sceAudioChRelease |
| `0x95fd0c2d` | `0x08BA6954` | sceAudioChangeChannelConfig |
| `0xb011922f` | `0x08BA695C` | sceAudioGetChannelRestLength |
| `0xb7e1d8e7` | `0x08BA6964` | sceAudioChangeChannelVolume |
| `0xcb2e439e` | `0x08BA696C` | sceAudioSetChannelDataLen |
| `0xe2d56b2d` | `0x08BA6974` | sceAudioOutputPanned |
| `0x647cef33` | `0x08BA697C` | sceAudioOutput2GetRestSample |

## sceSasCore (27 funciones) · P1

| NID | Stub | Función |
|---|---|---|
| `0x019b25eb` | `0x08BA6D84` | __sceSasSetADSR |
| `0x07f58c24` | `0x08BA6D8C` | __sceSasGetAllEnvelopeHeights |
| `0x267a6dd2` | `0x08BA6D94` | __sceSasRevParam |
| `0x2c8e6ab3` | `0x08BA6D9C` | __sceSasGetPauseFlag |
| `0x33d4ab37` | `0x08BA6DA4` | __sceSasRevType |
| `0x42778a9f` | `0x08BA6DAC` | __sceSasInit |
| `0x440ca7d8` | `0x08BA6DB4` | __sceSasSetVolume |
| `0x50a14dfc` | `0x08BA6DBC` | __sceSasCoreWithMix |
| `0x5f9529f6` | `0x08BA6DC4` | __sceSasSetSL |
| `0x68a46b95` | `0x08BA6DCC` | __sceSasGetEndFlag |
| `0x74ae582a` | `0x08BA6DD4` | __sceSasGetEnvelopeHeight |
| `0x76f01aca` | `0x08BA6DDC` | __sceSasSetKeyOn |
| `0x787d04d5` | `0x08BA6DE4` | __sceSasSetPause |
| `0x99944089` | `0x08BA6DEC` | __sceSasSetVoice |
| `0x9ec3676a` | `0x08BA6DF4` | __sceSasSetADSRmode |
| `0xa0cf2fa4` | `0x08BA6DFC` | __sceSasSetKeyOff |
| `0xa3589d81` | `0x08BA6E04` | __sceSasCore |
| `0xad84d37f` | `0x08BA6E0C` | __sceSasSetPitch |
| `0xb7660a23` | `0x08BA6E14` | __sceSasSetNoise |
| `0xbd11b7c2` | `0x08BA6E1C` | __sceSasGetGrain |
| `0xcbcd4f79` | `0x08BA6E24` | __sceSasSetSimpleADSR |
| `0xd1e0a01e` | `0x08BA6E2C` | __sceSasSetGrain |
| `0xd5a229c9` | `0x08BA6E34` | __sceSasRevEVOL |
| `0xe175ef66` | `0x08BA6E3C` | __sceSasGetOutputmode |
| `0xe1cd9561` | `0x08BA6E44` | __sceSasSetVoicePCM |
| `0xe855bf76` | `0x08BA6E4C` | __sceSasSetOutputmode |
| `0xf983b186` | `0x08BA6E54` | __sceSasRevVON |

## sceWlanDrv (1 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0xd7763699` | `0x08BA6F9C` | sceWlanGetSwitchState |

## sceNetAdhoc (6 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0xe1d621d7` | `0x08BA6B1C` | sceNetAdhocInit |
| `0x6f92741b` | `0x08BA6B24` | sceNetAdhocPdpCreate |
| `0x7f27bb5e` | `0x08BA6B2C` | sceNetAdhocPdpDelete |
| `0xabed3790` | `0x08BA6B34` | sceNetAdhocPdpSend |
| `0xc7c1fc57` | `0x08BA6B3C` | sceNetAdhocGetPdpStat |
| `0xdfe53e03` | `0x08BA6B44` | sceNetAdhocPdpRecv |

## sceNetApctl (6 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x24fe91a1` | `0x08BA6B9C` | sceNetApctlDisconnect |
| `0x2befdf23` | `0x08BA6BA4` | sceNetApctlGetInfo |
| `0x5963991b` | `0x08BA6BAC` | sceNetApctlDelHandler |
| `0x8abadd51` | `0x08BA6BB4` | sceNetApctlAddHandler |
| `0xb3edd0ec` | `0x08BA6BBC` | sceNetApctlTerm |
| `0xe2f91f9b` | `0x08BA6BC4` | sceNetApctlInit |

## sceNetAdhocctl (6 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x20b317a0` | `0x08BA6B4C` | sceNetAdhocctlAddHandler |
| `0x34401d65` | `0x08BA6B54` | sceNetAdhocctlDisconnect |
| `0x6402490b` | `0x08BA6B5C` | sceNetAdhocctlDelHandler |
| `0x9d689e13` | `0x08BA6B64` | sceNetAdhocctlTerm |
| `0xded9d28e` | `0x08BA6B6C` | sceNetAdhocctlGetParameter |
| `0xe26f226e` | `0x08BA6B74` | sceNetAdhocctlInit |

## sceNet (4 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x0bf0a3ae` | `0x08BA6AFC` | sceNetGetLocalEtherAddr |
| `0x281928a9` | `0x08BA6B04` | sceNetTerm |
| `0x39af39a6` | `0x08BA6B0C` | sceNetInit |
| `0x89360950` | `0x08BA6B14` | sceNetEtherNtostr |

## sceNetInet (18 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x17943399` | `0x08BA6BCC` | sceNetInetInit |
| `0xa9ed66b9` | `0x08BA6BD4` | sceNetInetTerm |
| `0x05038fc7` | `0x08BA6BDC` | sceNetInetSendto |
| `0x162e6fd5` | `0x08BA6BE4` | sceNetInetGetsockname |
| `0x1a33f9ae` | `0x08BA6BEC` | sceNetInetBind |
| `0x1bdf5d13` | `0x08BA6BF4` | sceNetInetInetAton |
| `0x2fe71fe7` | `0x08BA6BFC` | sceNetInetSetsockopt |
| `0x410b34aa` | `0x08BA6C04` | sceNetInetConnect |
| `0x4a114c7c` | `0x08BA6C0C` | sceNetInetGetsockopt |
| `0x5be8d595` | `0x08BA6C14` | sceNetInetSelect |
| `0x7aa671bc` | `0x08BA6C1C` | sceNetInetSend |
| `0x8b7b220f` | `0x08BA6C24` | sceNetInetSocket |
| `0x8d7284ea` | `0x08BA6C2C` | sceNetInetClose |
| `0xb75d5b0a` | `0x08BA6C34` | sceNetInetInetAddr |
| `0xc91142e4` | `0x08BA6C3C` | sceNetInetRecvfrom |
| `0xcda85c99` | `0x08BA6C44` | sceNetInetRecv |
| `0xd0792666` | `0x08BA6C4C` | sceNetInetInetNtop |
| `0xfbabe411` | `0x08BA6C54` | sceNetInetGetErrno |

## sceNetResolver (5 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x6138194a` | `0x08BA6C5C` | sceNetResolverTerm |
| `0xf3370e61` | `0x08BA6C64` | sceNetResolverInit |
| `0x224c5f44` | `0x08BA6C6C` | sceNetResolverStartNtoA |
| `0x244172af` | `0x08BA6C74` | sceNetResolverCreate |
| `0x94523e09` | `0x08BA6C7C` | sceNetResolverDelete |

## sceNetApDialogDummy (4 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x3811281e` | `0x08BA6B7C` | _desconocido_ |
| `0xbb73ff67` | `0x08BA6B84` | _desconocido_ |
| `0xca9be5bf` | `0x08BA6B8C` | _desconocido_ |
| `0xf213be65` | `0x08BA6B94` | _desconocido_ |

## sceParseUri (1 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x568518c9` | `0x08BA6D3C` | sceUriParse |

## sceHttp (27 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x0282a3bd` | `0x08BA6A14` | sceHttpGetContentLength |
| `0x0b12abfb` | `0x08BA6A1C` | sceHttpDisableCookie |
| `0x1f0fc3e3` | `0x08BA6A24` | sceHttpSetRecvTimeOut |
| `0x2255551e` | `0x08BA6A2C` | sceHttpGetNetworkPspError |
| `0x3eaba285` | `0x08BA6A34` | sceHttpAddExtraHeader |
| `0x47347b50` | `0x08BA6A3C` | sceHttpCreateRequest |
| `0x4cc7d78f` | `0x08BA6A44` | sceHttpGetStatusCode |
| `0x5152773b` | `0x08BA6A4C` | sceHttpDeleteConnection |
| `0x76d1363b` | `0x08BA6A54` | sceHttpSaveSystemCookie |
| `0x87797bdd` | `0x08BA6A5C` | sceHttpsLoadDefaultCert |
| `0x8acd1f73` | `0x08BA6A64` | sceHttpSetConnectTimeOut |
| `0x8eefd953` | `0x08BA6A6C` | sceHttpCreateConnection |
| `0x9988172d` | `0x08BA6A74` | sceHttpSetSendTimeOut |
| `0x9b1f1f36` | `0x08BA6A7C` | sceHttpCreateTemplate |
| `0xa5512e01` | `0x08BA6A84` | sceHttpDeleteRequest |
| `0xab1abe07` | `0x08BA6A8C` | sceHttpInit |
| `0xb3faf831` | `0x08BA6A94` | sceHttpsDisableOption |
| `0xbb70706f` | `0x08BA6A9C` | sceHttpSendRequest |
| `0xc10b6bd9` | `0x08BA6AA4` | sceHttpAbortRequest |
| `0xd1c8945e` | `0x08BA6AAC` | sceHttpEnd |
| `0xdb266ccf` | `0x08BA6AB4` | sceHttpGetAllHeader |
| `0xe4d21302` | `0x08BA6ABC` | sceHttpsInit |
| `0xedeeb999` | `0x08BA6AC4` | sceHttpReadData |
| `0xf1657b22` | `0x08BA6ACC` | sceHttpLoadSystemCookie |
| `0xf49934f6` | `0x08BA6AD4` | sceHttpSetMallocFunction |
| `0xf9d8eb63` | `0x08BA6ADC` | sceHttpsEnd |
| `0xfcf8c055` | `0x08BA6AE4` | sceHttpDeleteTemplate |

## sceParseHttp (1 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0xad7bfdef` | `0x08BA6D34` | sceParseHttpResponseHeader |

## sceSsl (2 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x191cdeff` | `0x08BA6E5C` | sceSslEnd |
| `0x957ecbe2` | `0x08BA6E64` | sceSslInit |

## sceNp (4 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x37e1e274` | `0x08BA6C84` | sceNpTerm |
| `0x7e0864df` | `0x08BA6C8C` | sceNpGetUserProfile |
| `0x857b47d3` | `0x08BA6C94` | sceNpInit |
| `0xbb069a87` | `0x08BA6C9C` | sceNpGetContentRatingFlag |

## sceNpAuth (4 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x3f1c1f70` | `0x08BA6CA4` | sceNpAuthGetTicket |
| `0x4ec1f667` | `0x08BA6CAC` | sceNpAuthTerm |
| `0xa1de86f8` | `0x08BA6CB4` | sceNpAuthInit |
| `0xcd86a656` | `0x08BA6CBC` | sceNpAuthCreateStartRequest |

## sceNpService (14 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x00acfac3` | `0x08BA6CC4` | sceNpServiceTerm |
| `0x0f8f5821` | `0x08BA6CCC` | sceNpServiceInit |
| `0x168b8de5` | `0x08BA6CD4` | _desconocido_ |
| `0x1da3e950` | `0x08BA6CDC` | _desconocido_ |
| `0x4e851b10` | `0x08BA6CE4` | sceNpRosterGetFriendListEntry |
| `0x506c318d` | `0x08BA6CEC` | sceNpRosterGetBlockListEntry |
| `0x5494274b` | `0x08BA6CF4` | sceNpLookupCreateTransactionCtx |
| `0x58251346` | `0x08BA6CFC` | sceNpRosterGetFriendListEntryCount |
| `0x66c64821` | `0x08BA6D04` | sceNpRosterDeleteRequest |
| `0x78802d5f` | `0x08BA6D0C` | _desconocido_ |
| `0x90e4db6a` | `0x08BA6D14` | _desconocido_ |
| `0xa01443aa` | `0x08BA6D1C` | sceNpRosterGetBlockListEntryCount |
| `0xa670d3a3` | `0x08BA6D24` | sceNpLookupDestroyTransactionCtx |
| `0xbe22eea3` | `0x08BA6D2C` | sceNpRosterCreateRequest |

## scePspNpDrm_user (3 funciones) · P2

| NID | Stub | Función |
|---|---|---|
| `0x08d98894` | `0x08BA6D54` | sceNpDrmEdataSetupKey |
| `0x219ef5cc` | `0x08BA6D5C` | sceNpDrmEdataGetDataSize |
| `0xa1336091` | `0x08BA6D64` | sceNpDrmSetLicenseeKey |

## InterruptManager (3 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0xca04a2b9` | `0x08BA6544` | sceKernelRegisterSubIntrHandler |
| `0xd61e6961` | `0x08BA654C` | sceKernelReleaseSubIntrHandler |
| `0xfb8e22ec` | `0x08BA6554` | sceKernelEnableSubIntr |

## sceAtrac3plus (15 funciones) · P1

| NID | Stub | Función |
|---|---|---|
| `0x2dd3e298` | `0x08BA689C` | sceAtracGetBufferInfoForResetting |
| `0x36faabfb` | `0x08BA68A4` | sceAtracGetNextSample |
| `0x5622b7c1` | `0x08BA68AC` | sceAtracSetAA3DataAndGetID |
| `0x5d268707` | `0x08BA68B4` | sceAtracGetStreamDataInfo |
| `0x61eb33f5` | `0x08BA68BC` | sceAtracReleaseAtracID |
| `0x644e5607` | `0x08BA68C4` | sceAtracResetPlayPosition |
| `0x6a8c3cd5` | `0x08BA68CC` | sceAtracDecodeData |
| `0x7a20e7af` | `0x08BA68D4` | sceAtracSetDataAndGetID |
| `0x7db31251` | `0x08BA68DC` | sceAtracAddStreamData |
| `0x83e85ea0` | `0x08BA68E4` | sceAtracGetSecondBufferInfo |
| `0x868120b5` | `0x08BA68EC` | sceAtracSetLoopNum |
| `0x9ae849a7` | `0x08BA68F4` | sceAtracGetRemainFrame |
| `0xa2bba8be` | `0x08BA68FC` | sceAtracGetSoundSample |
| `0xe88f759b` | `0x08BA6904` | sceAtracGetInternalErrorInfo |
| `0xfaa4f89b` | `0x08BA690C` | sceAtracGetLoopStatus |

## StdioForUser (3 funciones) · P0

| NID | Stub | Función |
|---|---|---|
| `0x172d316e` | `0x08BA6684` | sceKernelStdin |
| `0xa6bab2e9` | `0x08BA668C` | sceKernelStdout |
| `0xf78ba90a` | `0x08BA6694` | sceKernelStderr |
