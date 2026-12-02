/* Generato da tools/gen_umdf_tables.py: non modificare a mano. */
#include "umdf/iface.h"

static const char *const m_IDriverEntry[] = {"QueryInterface", "AddRef", "Release", "OnInitialize", "OnDeviceAdd", "OnDeinitialize"};
static const char *const m_IFileCallbackCleanup[] = {"QueryInterface", "AddRef", "Release", "OnCleanupFile"};
static const char *const m_IFileCallbackClose[] = {"QueryInterface", "AddRef", "Release", "OnCloseFile"};
static const char *const m_IImpersonateCallback[] = {"QueryInterface", "AddRef", "Release", "OnImpersonate"};
static const char *const m_IObjectCleanup[] = {"QueryInterface", "AddRef", "Release", "OnCleanup"};
static const char *const m_IPnpCallback[] = {"QueryInterface", "AddRef", "Release", "OnD0Entry", "OnD0Exit", "OnSurpriseRemoval", "OnQueryRemove", "OnQueryStop"};
static const char *const m_IPnpCallbackHardware[] = {"QueryInterface", "AddRef", "Release", "OnPrepareHardware", "OnReleaseHardware"};
static const char *const m_IPnpCallbackHardware2[] = {"QueryInterface", "AddRef", "Release", "OnPrepareHardware", "OnReleaseHardware"};
static const char *const m_IPnpCallbackHardwareInterrupt[] = {"QueryInterface", "AddRef", "Release", "OnD0EntryPostInterruptsEnabled", "OnD0ExitPreInterruptsDisabled"};
static const char *const m_IPnpCallbackRemoteInterfaceNotification[] = {"QueryInterface", "AddRef", "Release", "OnRemoteInterfaceArrival"};
static const char *const m_IPnpCallbackSelfManagedIo[] = {"QueryInterface", "AddRef", "Release", "OnSelfManagedIoCleanup", "OnSelfManagedIoFlush", "OnSelfManagedIoInit", "OnSelfManagedIoSuspend", "OnSelfManagedIoRestart", "OnSelfManagedIoStop"};
static const char *const m_IPowerPolicyCallbackWakeFromS0[] = {"QueryInterface", "AddRef", "Release", "OnArmWakeFromS0", "OnDisarmWakeFromS0", "OnWakeFromS0Triggered"};
static const char *const m_IPowerPolicyCallbackWakeFromSx[] = {"QueryInterface", "AddRef", "Release", "OnArmWakeFromSx", "OnDisarmWakeFromSx", "OnWakeFromSxTriggered"};
static const char *const m_IQueueCallbackCreate[] = {"QueryInterface", "AddRef", "Release", "OnCreateFile"};
static const char *const m_IQueueCallbackDefaultIoHandler[] = {"QueryInterface", "AddRef", "Release", "OnDefaultIoHandler"};
static const char *const m_IQueueCallbackDeviceIoControl[] = {"QueryInterface", "AddRef", "Release", "OnDeviceIoControl"};
static const char *const m_IQueueCallbackIoCanceledOnQueue[] = {"QueryInterface", "AddRef", "Release", "OnIoCanceledOnQueue"};
static const char *const m_IQueueCallbackIoResume[] = {"QueryInterface", "AddRef", "Release", "OnIoResume"};
static const char *const m_IQueueCallbackIoStop[] = {"QueryInterface", "AddRef", "Release", "OnIoStop"};
static const char *const m_IQueueCallbackRead[] = {"QueryInterface", "AddRef", "Release", "OnRead"};
static const char *const m_IQueueCallbackStateChange[] = {"QueryInterface", "AddRef", "Release", "OnStateChange"};
static const char *const m_IQueueCallbackWrite[] = {"QueryInterface", "AddRef", "Release", "OnWrite"};
static const char *const m_IRemoteInterfaceCallbackEvent[] = {"QueryInterface", "AddRef", "Release", "OnRemoteInterfaceEvent"};
static const char *const m_IRemoteInterfaceCallbackRemoval[] = {"QueryInterface", "AddRef", "Release", "OnRemoteInterfaceRemoval"};
static const char *const m_IRemoteTargetCallbackRemoval[] = {"QueryInterface", "AddRef", "Release", "OnRemoteTargetQueryRemove", "OnRemoteTargetRemoveCanceled", "OnRemoteTargetRemoveComplete"};
static const char *const m_IRequestCallbackCancel[] = {"QueryInterface", "AddRef", "Release", "OnCancel"};
static const char *const m_IRequestCallbackRequestCompletion[] = {"QueryInterface", "AddRef", "Release", "OnCompletion"};
static const char *const m_IWDFCmResourceList[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "GetCount", "GetDescriptor"};
static const char *const m_IWDFDevice[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveDevicePropertyStore", "GetDriver", "RetrieveDeviceInstanceId", "GetDefaultIoTarget", "CreateWdfFile", "GetDefaultIoQueue", "CreateIoQueue", "CreateDeviceInterface", "AssignDeviceInterfaceState", "RetrieveDeviceName", "PostEvent", "ConfigureRequestDispatching", "SetPnpState", "GetPnpState", "CommitPnpState", "CreateRequest", "CreateSymbolicLink"};
static const char *const m_IWDFDevice2[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveDevicePropertyStore", "GetDriver", "RetrieveDeviceInstanceId", "GetDefaultIoTarget", "CreateWdfFile", "GetDefaultIoQueue", "CreateIoQueue", "CreateDeviceInterface", "AssignDeviceInterfaceState", "RetrieveDeviceName", "PostEvent", "ConfigureRequestDispatching", "SetPnpState", "GetPnpState", "CommitPnpState", "CreateRequest", "CreateSymbolicLink", "AssignS0IdleSettings", "StopIdle", "ResumeIdle", "CreateSymbolicLinkWithReferenceString", "RegisterRemoteInterfaceNotification", "CreateRemoteInterface", "CreateRemoteTarget", "GetDeviceStackIoTypePreference", "AssignSxWakeSettings", "GetSystemPowerAction"};
static const char *const m_IWDFDevice3[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveDevicePropertyStore", "GetDriver", "RetrieveDeviceInstanceId", "GetDefaultIoTarget", "CreateWdfFile", "GetDefaultIoQueue", "CreateIoQueue", "CreateDeviceInterface", "AssignDeviceInterfaceState", "RetrieveDeviceName", "PostEvent", "ConfigureRequestDispatching", "SetPnpState", "GetPnpState", "CommitPnpState", "CreateRequest", "CreateSymbolicLink", "AssignS0IdleSettings", "StopIdle", "ResumeIdle", "CreateSymbolicLinkWithReferenceString", "RegisterRemoteInterfaceNotification", "CreateRemoteInterface", "CreateRemoteTarget", "GetDeviceStackIoTypePreference", "AssignSxWakeSettings", "GetSystemPowerAction", "MapIoSpace", "UnmapIoSpace", "GetHardwareRegisterMappedAddress", "ReadFromHardware", "WriteToHardware", "CreateInterrupt", "CreateWorkItem", "AssignS0IdleSettingsEx"};
static const char *const m_IWDFDeviceInitialize[] = {"QueryInterface", "AddRef", "Release", "SetFilter", "SetLockingConstraint", "RetrieveDevicePropertyStore", "SetPowerPolicyOwnership", "AutoForwardCreateCleanupClose", "RetrieveDeviceInstanceId", "SetPnpCapability", "GetPnpCapability"};
static const char *const m_IWDFDeviceInitialize2[] = {"QueryInterface", "AddRef", "Release", "SetFilter", "SetLockingConstraint", "RetrieveDevicePropertyStore", "SetPowerPolicyOwnership", "AutoForwardCreateCleanupClose", "RetrieveDeviceInstanceId", "SetPnpCapability", "GetPnpCapability", "SetIoTypePreference"};
static const char *const m_IWDFDriver[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "CreateDevice", "CreateWdfObject", "CreatePreallocatedWdfMemory", "CreateWdfMemory", "IsVersionAvailable", "RetrieveVersionString"};
static const char *const m_IWDFDriverCreatedFile[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveFileName", "GetDevice", "Close"};
static const char *const m_IWDFFile[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveFileName", "GetDevice"};
static const char *const m_IWDFFile2[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveFileName", "GetDevice", "RetrieveCountedFileName", "GetRelatedFileObject"};
static const char *const m_IWDFFile3[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "RetrieveFileName", "GetDevice", "RetrieveCountedFileName", "GetRelatedFileObject", "GetInitiatorProcessId"};
static const char *const m_IWDFFileHandleTargetFactory[] = {"QueryInterface", "AddRef", "Release", "CreateFileHandleTarget"};
static const char *const m_IWDFInterrupt[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "Enable", "Disable", "GetDevice", "GetInfo", "SetPolicy", "SetExtendedPolicy", "AcquireInterruptLock", "ReleaseInterruptLock", "QueueWorkItemForIsr", "TryToAcquireInterruptLock"};
static const char *const m_IWDFIoQueue[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "GetDevice", "ConfigureRequestDispatching", "GetState", "RetrieveNextRequest", "RetrieveNextRequestByFileObject", "Start", "Stop", "StopSynchronously", "Drain", "DrainSynchronously", "Purge", "PurgeSynchronously"};
static const char *const m_IWDFIoRequest[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "CompleteWithInformation", "SetInformation", "Complete", "SetCompletionCallback", "GetType", "GetCreateParameters", "GetReadParameters", "GetWriteParameters", "GetDeviceIoControlParameters", "GetOutputMemory", "GetInputMemory", "MarkCancelable", "UnmarkCancelable", "CancelSentRequest", "ForwardToIoQueue", "Send", "GetFileObject", "FormatUsingCurrentType", "GetRequestorProcessId", "GetIoQueue", "Impersonate", "IsFrom32BitProcess", "GetCompletionParams"};
static const char *const m_IWDFIoRequest2[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "CompleteWithInformation", "SetInformation", "Complete", "SetCompletionCallback", "GetType", "GetCreateParameters", "GetReadParameters", "GetWriteParameters", "GetDeviceIoControlParameters", "GetOutputMemory", "GetInputMemory", "MarkCancelable", "UnmarkCancelable", "CancelSentRequest", "ForwardToIoQueue", "Send", "GetFileObject", "FormatUsingCurrentType", "GetRequestorProcessId", "GetIoQueue", "Impersonate", "IsFrom32BitProcess", "GetCompletionParams", "Reuse", "GetRequestorMode", "IsFromUserModeDriver", "RetrieveInputBuffer", "RetrieveOutputBuffer", "RetrieveInputMemory", "RetrieveOutputMemory", "GetEffectiveIoType", "GetCreateParametersEx", "GetQueryInformationParameters", "GetSetInformationParameters", "IsCanceled", "GetStatus", "StopAcknowledge", "Requeue"};
static const char *const m_IWDFIoRequest3[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "CompleteWithInformation", "SetInformation", "Complete", "SetCompletionCallback", "GetType", "GetCreateParameters", "GetReadParameters", "GetWriteParameters", "GetDeviceIoControlParameters", "GetOutputMemory", "GetInputMemory", "MarkCancelable", "UnmarkCancelable", "CancelSentRequest", "ForwardToIoQueue", "Send", "GetFileObject", "FormatUsingCurrentType", "GetRequestorProcessId", "GetIoQueue", "Impersonate", "IsFrom32BitProcess", "GetCompletionParams", "Reuse", "GetRequestorMode", "IsFromUserModeDriver", "RetrieveInputBuffer", "RetrieveOutputBuffer", "RetrieveInputMemory", "RetrieveOutputMemory", "GetEffectiveIoType", "GetCreateParametersEx", "GetQueryInformationParameters", "GetSetInformationParameters", "IsCanceled", "GetStatus", "StopAcknowledge", "Requeue", "SetUserModeDriverInitiatedIo", "GetUserModeDriverInitiatedIo", "RetrieveActivityId", "SetActivityId"};
static const char *const m_IWDFIoRequestCompletionParams[] = {"QueryInterface", "AddRef", "Release", "GetCompletionStatus", "GetInformation", "GetCompletedRequestType", "GetWriteParameters", "GetReadParameters", "GetIoctlParameters"};
static const char *const m_IWDFIoTarget[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "GetTargetFile", "CancelSentRequestsForFile", "FormatRequestForRead", "FormatRequestForWrite", "FormatRequestForIoctl"};
static const char *const m_IWDFIoTarget2[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "GetTargetFile", "CancelSentRequestsForFile", "FormatRequestForRead", "FormatRequestForWrite", "FormatRequestForIoctl", "FormatRequestForFlush", "FormatRequestForSetInformation", "FormatRequestForQueryInformation"};
static const char *const m_IWDFIoTargetStateManagement[] = {"QueryInterface", "AddRef", "Release", "GetState", "Start", "Stop", "Remove"};
static const char *const m_IWDFMemory[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "CopyFromMemory", "CopyToBuffer", "CopyFromBuffer", "GetSize", "GetDataBuffer", "SetBuffer"};
static const char *const m_IWDFNamedPropertyStore[] = {"QueryInterface", "AddRef", "Release", "GetNamedValue", "SetNamedValue", "GetNameCount", "GetNameAt"};
static const char *const m_IWDFNamedPropertyStore2[] = {"QueryInterface", "AddRef", "Release", "GetNamedValue", "SetNamedValue", "GetNameCount", "GetNameAt", "DeleteNamedValue"};
static const char *const m_IWDFObject[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock"};
static const char *const m_IWDFPropertyStoreFactory[] = {"QueryInterface", "AddRef", "Release", "RetrieveDevicePropertyStore"};
static const char *const m_IWDFRemoteInterface[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock"};
static const char *const m_IWDFRemoteInterfaceInitialize[] = {"QueryInterface", "AddRef", "Release", "GetInterfaceGuid", "RetrieveSymbolicLink"};
static const char *const m_IWDFRemoteTarget[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "GetTargetFile", "CancelSentRequestsForFile", "FormatRequestForRead", "FormatRequestForWrite", "FormatRequestForIoctl", "FormatRequestForFlush", "FormatRequestForSetInformation", "FormatRequestForQueryInformation", "OpenRemoteInterface", "OpenFileByName", "Close", "CloseForQueryRemove", "Reopen", "GetState", "Start", "Stop"};
static const char *const m_IWDFRequestCompletionParams[] = {"QueryInterface", "AddRef", "Release", "GetCompletionStatus", "GetInformation", "GetCompletedRequestType"};
static const char *const m_IWDFUnifiedPropertyStore[] = {"QueryInterface", "AddRef", "Release", "SetPropertyData", "GetPropertyData"};
static const char *const m_IWDFUnifiedPropertyStoreFactory[] = {"QueryInterface", "AddRef", "Release", "RetrieveUnifiedDevicePropertyStore"};
static const char *const m_IWDFWorkItem[] = {"QueryInterface", "AddRef", "Release", "DeleteWdfObject", "AssignContext", "RetrieveContext", "AcquireLock", "ReleaseLock", "Enqueue", "Flush", "GetParentObject"};

const struct umdf_iface_info umdf_ifaces[] = {
    {"IDriverEntry", {0x1bec7499, 0x8881, 0x4f2b, {0xb0, 0x1c, 0xa1, 0xa9, 0x07, 0x30, 0x4a, 0xfc}}, 6, m_IDriverEntry},
    {"IFileCallbackCleanup", {0x35C5F79C, 0x6D81, 0x4819, {0xAA, 0x64, 0xD6, 0xA8, 0x93, 0x9D, 0x94, 0xD6}}, 4, m_IFileCallbackCleanup},
    {"IFileCallbackClose", {0xC28FD731, 0xF3F1, 0x4573, {0x97, 0xDC, 0x62, 0x0F, 0x72, 0xD0, 0x13, 0xA6}}, 4, m_IFileCallbackClose},
    {"IImpersonateCallback", {0x99B01D17, 0x9FBD, 0x4aa6, {0xB1, 0x6D, 0x82, 0xDA, 0xB6, 0xA4, 0x10, 0x7F}}, 4, m_IImpersonateCallback},
    {"IObjectCleanup", {0x244ABE3A, 0xABBC, 0x43b1, {0xA8, 0x77, 0xF0, 0x00, 0x77, 0x55, 0x0E, 0x6A}}, 4, m_IObjectCleanup},
    {"IPnpCallback", {0x27C32374, 0xCC45, 0x4840, {0x85, 0x7E, 0x8E, 0x5E, 0xF7, 0xC0, 0xEB, 0xFF}}, 8, m_IPnpCallback},
    {"IPnpCallbackHardware", {0x51433BD3, 0xC7C1, 0x4bd8, {0xB4, 0xC1, 0xAB, 0x1E, 0x03, 0x46, 0x26, 0xCC}}, 5, m_IPnpCallbackHardware},
    {"IPnpCallbackHardware2", {0x1493CD1B, 0xC546, 0x46bb, {0xBF, 0x47, 0xB2, 0x74, 0x65, 0x09, 0x33, 0x93}}, 5, m_IPnpCallbackHardware2},
    {"IPnpCallbackHardwareInterrupt", {0x3856FEF1, 0xA858, 0x41fd, {0x9B, 0xE4, 0xFA, 0x90, 0x01, 0x09, 0x99, 0xB1}}, 5, m_IPnpCallbackHardwareInterrupt},
    {"IPnpCallbackRemoteInterfaceNotification", {0xF9D48F27, 0xBDBE, 0x4A96, {0xAF, 0x96, 0x0E, 0x53, 0xE2, 0xA4, 0x36, 0xEC}}, 4, m_IPnpCallbackRemoteInterfaceNotification},
    {"IPnpCallbackSelfManagedIo", {0xD1C9CA4C, 0x46AA, 0x46f8, {0xBD, 0x8C, 0x6C, 0xA9, 0xDE, 0xB1, 0x33, 0x40}}, 9, m_IPnpCallbackSelfManagedIo},
    {"IPowerPolicyCallbackWakeFromS0", {0x7EE9F0FA, 0x5A1A, 0x48df, {0xA3, 0x5E, 0x8D, 0xB4, 0x2F, 0x51, 0x9B, 0x66}}, 6, m_IPowerPolicyCallbackWakeFromS0},
    {"IPowerPolicyCallbackWakeFromSx", {0x3AB1426D, 0x689C, 0x4220, {0x90, 0x1E, 0x03, 0xC6, 0xD9, 0x09, 0xB5, 0xF5}}, 6, m_IPowerPolicyCallbackWakeFromSx},
    {"IQueueCallbackCreate", {0x7D8899F0, 0x8DA9, 0x435f, {0x98, 0x3C, 0x7E, 0x17, 0xD4, 0x35, 0x69, 0x97}}, 4, m_IQueueCallbackCreate},
    {"IQueueCallbackDefaultIoHandler", {0x15FB6D38, 0xFDD8, 0x4005, {0x8E, 0x55, 0xEB, 0x0B, 0x98, 0x31, 0x34, 0x99}}, 4, m_IQueueCallbackDefaultIoHandler},
    {"IQueueCallbackDeviceIoControl", {0xC5411408, 0x0F1E, 0x4ed6, {0xA4, 0x12, 0x36, 0xDD, 0x15, 0xEE, 0xE7, 0x07}}, 4, m_IQueueCallbackDeviceIoControl},
    {"IQueueCallbackIoCanceledOnQueue", {0x746383C4, 0x00A7, 0x4200, {0x80, 0x73, 0xC0, 0x2D, 0x07, 0x69, 0x76, 0xBE}}, 4, m_IQueueCallbackIoCanceledOnQueue},
    {"IQueueCallbackIoResume", {0xBEE9FD3C, 0x3DDA, 0x4d9d, {0xA8, 0xFC, 0x02, 0xC3, 0x8D, 0x79, 0xF6, 0x63}}, 4, m_IQueueCallbackIoResume},
    {"IQueueCallbackIoStop", {0x3DE3B961, 0x88FB, 0x435a, {0x9C, 0x14, 0x08, 0x68, 0xFB, 0x4F, 0xC6, 0x23}}, 4, m_IQueueCallbackIoStop},
    {"IQueueCallbackRead", {0xC3072620, 0x1DA6, 0x48fb, {0xB4, 0xFE, 0xED, 0x65, 0x2B, 0x16, 0xAE, 0xB2}}, 4, m_IQueueCallbackRead},
    {"IQueueCallbackStateChange", {0xE7ECE381, 0x7CB1, 0x468a, {0xBC, 0x43, 0xAB, 0xD5, 0x94, 0x8F, 0xFC, 0x75}}, 4, m_IQueueCallbackStateChange},
    {"IQueueCallbackWrite", {0x4888CBC5, 0x3FA2, 0x4ea3, {0x89, 0xA3, 0xC2, 0x0E, 0xD6, 0xE0, 0x47, 0x78}}, 4, m_IQueueCallbackWrite},
    {"IRemoteInterfaceCallbackEvent", {0xC50A4804, 0x7A31, 0x4C81, {0x9A, 0xB7, 0xE6, 0x60, 0x82, 0xF7, 0x99, 0x56}}, 4, m_IRemoteInterfaceCallbackEvent},
    {"IRemoteInterfaceCallbackRemoval", {0xEE9BAEED, 0xB8D7, 0x4097, {0xBE, 0x80, 0x04, 0x2D, 0xF7, 0x8F, 0xFB, 0xFD}}, 4, m_IRemoteInterfaceCallbackRemoval},
    {"IRemoteTargetCallbackRemoval", {0xB3A0D163, 0xC4DD, 0x49CC, {0xAE, 0xD2, 0xFF, 0x52, 0x05, 0xC6, 0x7C, 0xE1}}, 6, m_IRemoteTargetCallbackRemoval},
    {"IRequestCallbackCancel", {0x4E9F1A77, 0x4587, 0x4235, {0x81, 0xC4, 0xE6, 0xD2, 0x45, 0x45, 0xA6, 0x56}}, 4, m_IRequestCallbackCancel},
    {"IRequestCallbackRequestCompletion", {0x8A7CC8CB, 0xCEB2, 0x46f6, {0x98, 0x51, 0x77, 0xBD, 0x34, 0x7A, 0x15, 0xC2}}, 4, m_IRequestCallbackRequestCompletion},
    {"IWDFCmResourceList", {0x9F4546E9, 0xFB4F, 0x4df6, {0xB8, 0xB8, 0xB3, 0x9E, 0x5D, 0x7D, 0x1A, 0xD4}}, 10, m_IWDFCmResourceList},
    {"IWDFDevice", {0xD657FE45, 0x460A, 0x49c3, {0x82, 0x19, 0x76, 0x6A, 0xE8, 0x03, 0x2A, 0x80}}, 25, m_IWDFDevice},
    {"IWDFDevice2", {0x1B0D07B1, 0xF596, 0x4A76, {0x99, 0xB3, 0xB9, 0x49, 0x2A, 0xD8, 0xDF, 0x9F}}, 35, m_IWDFDevice2},
    {"IWDFDevice3", {0x863D943A, 0xC9CD, 0x4655, {0xA8, 0xD6, 0xC8, 0x4E, 0xF4, 0x11, 0xCC, 0x0D}}, 43, m_IWDFDevice3},
    {"IWDFDeviceInitialize", {0x74CC381C, 0x0871, 0x43c1, {0x87, 0x8B, 0x3F, 0x7C, 0x9D, 0x16, 0x93, 0x3D}}, 11, m_IWDFDeviceInitialize},
    {"IWDFDeviceInitialize2", {0x424c00ba, 0xfcd0, 0x4c52, {0xbd, 0x4a, 0x6c, 0x5d, 0x3e, 0xc0, 0xdf, 0xd9}}, 12, m_IWDFDeviceInitialize2},
    {"IWDFDriver", {0xAD368EBE, 0x4139, 0x43e3, {0xA8, 0x75, 0x69, 0xB2, 0x66, 0xA9, 0x13, 0x9C}}, 14, m_IWDFDriver},
    {"IWDFDriverCreatedFile", {0xb7615d26, 0x494b, 0x47a6, {0xb4, 0xcf, 0x02, 0x71, 0xbc, 0xc3, 0xda, 0x4b}}, 11, m_IWDFDriverCreatedFile},
    {"IWDFFile", {0xCC8FE04B, 0xFE8B, 0x4245, {0xAF, 0xD6, 0xC3, 0x1B, 0xC8, 0x30, 0xC7, 0x91}}, 10, m_IWDFFile},
    {"IWDFFile2", {0x97893137, 0xCE7F, 0x4918, {0xBC, 0x43, 0xA9, 0x1A, 0xEF, 0x84, 0xB0, 0x43}}, 12, m_IWDFFile2},
    {"IWDFFile3", {0x7188CA4F, 0x1BD4, 0x4FBC, {0xA3, 0x4A, 0x2D, 0xC7, 0xB5, 0x7F, 0x17, 0xCC}}, 13, m_IWDFFile3},
    {"IWDFFileHandleTargetFactory", {0x1427b7e8, 0xe365, 0x400b, {0x9b, 0x92, 0x5a, 0xce, 0x55, 0x16, 0x8e, 0x25}}, 4, m_IWDFFileHandleTargetFactory},
    {"IWDFInterrupt", {0xAA2AD894, 0x1C27, 0x4ef4, {0xB6, 0x48, 0x0D, 0x22, 0x23, 0x52, 0x6B, 0x87}}, 18, m_IWDFInterrupt},
    {"IWDFIoQueue", {0xAE1162B9, 0x8B11, 0x4714, {0x99, 0x3D, 0x93, 0xDC, 0x48, 0xCC, 0x9E, 0x8A}}, 20, m_IWDFIoQueue},
    {"IWDFIoRequest", {0x896DF312, 0x22B4, 0x4a9d, {0x95, 0xDD, 0xA3, 0x64, 0xAA, 0xF5, 0x97, 0x69}}, 31, m_IWDFIoRequest},
    {"IWDFIoRequest2", {0x1B67F4CD, 0xB278, 0x4085, {0x93, 0xE7, 0x57, 0x97, 0x0D, 0x98, 0xB9, 0x2B}}, 46, m_IWDFIoRequest2},
    {"IWDFIoRequest3", {0x92795040, 0xB8AA, 0x487a, {0xB1, 0x10, 0xB8, 0x0E, 0xBB, 0xD4, 0x0B, 0x44}}, 50, m_IWDFIoRequest3},
    {"IWDFIoRequestCompletionParams", {0x723d4f3c, 0x7722, 0x4c49, {0x99, 0xae, 0x19, 0x59, 0x37, 0xbd, 0x95, 0x82}}, 9, m_IWDFIoRequestCompletionParams},
    {"IWDFIoTarget", {0xCC060D79, 0xC0C2, 0x407f, {0x8B, 0x10, 0xA5, 0xE9, 0x00, 0xFC, 0x34, 0x74}}, 13, m_IWDFIoTarget},
    {"IWDFIoTarget2", {0xeaebcbbb, 0xdeb5, 0x4849, {0x8a, 0xcf, 0xfb, 0x38, 0x33, 0x6b, 0x94, 0xc7}}, 16, m_IWDFIoTarget2},
    {"IWDFIoTargetStateManagement", {0x88b077aa, 0xeff6, 0x4eba, {0x9e, 0x4d, 0x06, 0x4c, 0x70, 0x82, 0x2b, 0x98}}, 7, m_IWDFIoTargetStateManagement},
    {"IWDFMemory", {0xAB098F88, 0x8F16, 0x472a, {0xB0, 0xBC, 0xEC, 0xA4, 0x64, 0x86, 0xC1, 0x02}}, 14, m_IWDFMemory},
    {"IWDFNamedPropertyStore", {0x394b48c9, 0xbca0, 0x498f, {0x8e, 0x2c, 0x01, 0x22, 0x54, 0x64, 0xa9, 0x32}}, 7, m_IWDFNamedPropertyStore},
    {"IWDFNamedPropertyStore2", {0x1464ee0e, 0x8e0f, 0x4fda, {0xb1, 0xa0, 0xb3, 0x61, 0x4c, 0x40, 0x5d, 0x56}}, 8, m_IWDFNamedPropertyStore2},
    {"IWDFObject", {0x64275C66, 0x2E71, 0x4060, {0xB5, 0xF4, 0x3A, 0x76, 0xDF, 0x96, 0xED, 0x3C}}, 8, m_IWDFObject},
    {"IWDFPropertyStoreFactory", {0x45BE7E06, 0x9B65, 0x434d, {0xA7, 0xD6, 0x95, 0x72, 0xD7, 0xF7, 0x3D, 0x53}}, 4, m_IWDFPropertyStoreFactory},
    {"IWDFRemoteInterface", {0x49CBAB14, 0xE7CF, 0x490B, {0x8C, 0xDD, 0xE0, 0xE6, 0xB2, 0xAC, 0x02, 0x47}}, 8, m_IWDFRemoteInterface},
    {"IWDFRemoteInterfaceInitialize", {0x8073D34C, 0x4A21, 0x4321, {0xB6, 0xC7, 0xA9, 0x63, 0xFB, 0xEC, 0xB6, 0xAD}}, 5, m_IWDFRemoteInterfaceInitialize},
    {"IWDFRemoteTarget", {0xd3ddb29d, 0xbb46, 0x48de, {0x90, 0x1b, 0x96, 0xbe, 0xd7, 0xb1, 0xd3, 0x50}}, 24, m_IWDFRemoteTarget},
    {"IWDFRequestCompletionParams", {0x707a2b42, 0x69b8, 0x4971, {0xa4, 0x9c, 0x40, 0x31, 0x86, 0x1e, 0x7a, 0xff}}, 6, m_IWDFRequestCompletionParams},
    {"IWDFUnifiedPropertyStore", {0x6B966713, 0xAC73, 0x4975, {0xAC, 0x3C, 0x9D, 0xF3, 0x1C, 0x68, 0xDA, 0x73}}, 5, m_IWDFUnifiedPropertyStore},
    {"IWDFUnifiedPropertyStoreFactory", {0x6AD8FAC3, 0x8B77, 0x4997, {0x99, 0xE4, 0x6B, 0x78, 0xC5, 0xF5, 0x48, 0xD6}}, 4, m_IWDFUnifiedPropertyStoreFactory},
    {"IWDFWorkItem", {0xE3142542, 0x5259, 0x4f20, {0xA1, 0xED, 0xF5, 0x70, 0x55, 0xAF, 0x92, 0x65}}, 11, m_IWDFWorkItem},
};
const int umdf_num_ifaces = 60;
