// <copyright file="GpuOption.cs" company="MaaAssistantArknights">
// Part of the MaaWpfGui project, maintained by the MaaAssistantArknights team (Maa Team)
// Copyright (C) 2021-2026 MaaAssistantArknights Contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License v3.0 only as published by
// the Free Software Foundation, either version 3 of the License, or
// any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY
// </copyright>

#nullable enable
using System;
using System.Buffers;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using MaaWpfGui.Configuration.Factory;
using MaaWpfGui.Configuration.Global;
using MaaWpfGui.Extensions;
using Microsoft.Win32;
using Serilog;
using Windows.Win32;
using Windows.Win32.Devices.DeviceAndDriverInstallation;
using Windows.Win32.Devices.Display;
using Windows.Win32.Devices.Properties;
using Windows.Win32.Foundation;
using Windows.Win32.Graphics.Direct3D;
using Windows.Win32.Graphics.Direct3D12;
using Windows.Win32.Graphics.Dxgi;

namespace MaaWpfGui.Helper;

public abstract class GpuOption
{
    private static readonly ILogger _logger = Log.ForContext<GpuOption>();

    // DEVPKEY_Gpu_Luid (DEVPROP_TYPE_UINT64) is not included in the Win32 metadata.
    // https://github.com/winsiderss/systeminformer/blob/02223bca896175ee32cfaf94da3198d7f25b6530/phnt/include/ntd3dkmt.h#L17
    private static readonly DEVPROPKEY _gpuLuidKey = new() {
        fmtid = new Guid("60b193cb-5276-4d0f-96fc-f173abad3ec6"),
        pid = 2,
    };

    public static GpuOption Disable => DisableOption.Instance;

    public static bool AllowDeprecatedGpu
    {
        get => ConfigFactory.Root.Gui.Performance.AllowDeprecatedGpu;
        set => ConfigFactory.Root.Gui.Performance.AllowDeprecatedGpu = value;
    }

    // use string literal to efficiently store uint16 array
    // https://github.com/torvalds/linux/blob/v6.10/drivers/gpu/drm/amd/amdgpu/amdgpu_drv.c#L1756
    private static ReadOnlySpan<ushort> AmdBlacklist => MemoryMarshal.Cast<char, ushort>(
        /* CHIP_TAHITI   */ "\u6780\u6784\u6788\u678A\u6790\u6791\u6792\u6798\u6799\u679A\u679B\u679E\u679F" +
        /* CHIP_PITCAIRN */ "\u6800\u6801\u6802\u6806\u6808\u6809\u6810\u6811\u6816\u6817\u6818\u6819" +
        /* CHIP_OLAND    */ "\u6600\u6601\u6602\u6603\u6604\u6605\u6606\u6607\u6608" +
        "\u6610\u6611\u6613\u6617\u6620\u6621\u6623\u6631" +
        /* CHIP_VERDE    */ "\u6820\u6821\u6822\u6823\u6824\u6825\u6826\u6827\u6828\u6829\u682A\u682B\u682C" +
        "\u682D\u682F\u6830\u6831\u6835\u6837\u6838\u6839\u683B\u683D\u683F" +
        /* CHIP_HAINAN   */ "\u6660\u6663\u6664\u6665\u6667\u666F" +
        /* CHIP_KAVERI   */ "\u1304\u1305\u1306\u1307\u1309\u130A\u130B\u130C\u130D\u130E\u130F" +
        "\u1310\u1311\u1312\u1313\u1315\u1316\u1317\u1318\u131B\u131C\u131D" +
        /* CHIP_BONAIRE  */ "\u6640\u6641\u6646\u6647\u6649\u6650\u6651\u6658\u665c\u665d\u665f" +
        /* CHIP_HAWAII   */ "\u67A0\u67A1\u67A2\u67A8\u67A9\u67AA\u67B0\u67B1\u67B8\u67B9\u67BA\u67BE" +
        /* CHIP_KABINI   */ "\u9830\u9831\u9832\u9833\u9834\u9835\u9836\u9837" +
        "\u9838\u9839\u983a\u983b\u983c\u983d\u983e\u983f" +
        /* CHIP_MULLINS  */ "\u9850\u9851\u9852\u9853\u9854\u9855\u9856\u9857" +
        "\u9858\u9859\u985A\u985B\u985C\u985D\u985E\u985F" +
        /* CHIP_TOPAZ    */ "\u6900\u6901\u6902\u6903\u6907" +
        /* CHIP_TONGA    */ "\u6920\u6921\u6928\u6929\u692B\u692F\u6930\u6938\u6939" +
        /* CHIP_FIJI     */ "\u7300\u730F" +
        /* CHIP_CARRIZO  */ "\u9870\u9874\u9875\u9876\u9877" +
        /* CHIP_STONEY   */ "\u98E4");

    // https://dgpu-docs.intel.com/devices/hardware-table.html#gpus-with-unsupported-drivers
    private static ReadOnlySpan<ushort> IntelBlacklist => MemoryMarshal.Cast<char, ushort>(
        /* Xe (Tiger Lake, Elkhart Lake, Jasper Lake, Rocket Lake, Alder Lake, Raptor Lake)    */ "\uA780\uA781" +
        "\uA788\uA789\uA78A\uA782\uA78B\uA783\uA7A0\uA7A1\uA7A8\uA7AA\uA7AB\uA7AC\uA7AD\uA7A9\uA721\u4905\u4907" +
        "\u4908\u4909\u4680\u4690\u4688\u468A\u468B\u4682\u4692\u4693\u46D3\u46D4\u46D0\u46D1\u46D2\u4626\u4628" +
        "\u462A\u46A2\u46B3\u46C2\u46A3\u46B2\u46C3\u46A0\u46B0\u46C0\u46A6\u46AA\u46A8\u46A1\u46B1\u46C1\u4C8A" +
        "\u4C8B\u4C90\u4C9A\u4E71\u4E61\u4E57\u4E55\u4E51\u4557\u4555\u4571\u4551\u4541\u9A59\u9A78\u9A60\u9A70" +
        "\u9A68\u9A40\u9A49" +
        /* Xe-LPG (Meteor Lake) */ "\u7D40\u7D45\u7D55\u7DD5" +
        /* Xe-LPG+ (Arrow Lake; Arc 140T 缺字问题, #17245 #17246) */ "\u7D51" +
        /* Gen11 */ "\u8A70\u8A71\u8A56\u8A58\u8A5B\u8A5D\u8A54\u8A5A\u8A5C\u8A57\u8A59\u8A50\u8A51\u8A52\u8A53" +
        /* Gen9  */ "\u3EA5\u3EA8\u3EA6\u3EA7\u3EA2\u3E90\u3E93\u3E99\u3E9C\u3EA1\u9BA5\u9BA8\u3EA4\u9B21\u9BA0" +
        "\u9BA2\u9BA4\u9BAA\u9BAB\u9BAC\u87CA\u3EA3\u9B41\u9BC0\u9BC2\u9BC4\u9BCA\u9BCB\u9BCC\u3E91\u3E92\u3E98" +
        "\u3E9B\u9BC5\u9BC8\u3E96\u3E9A\u3E94\u9BC6\u9BE6\u9BF6\u3EA9\u3EA0\u593B\u5923\u5926\u5927\u5917\u5912" +
        "\u591B\u5916\u5921\u591A\u591D\u591E\u591C\u87C0\u5913\u5915\u5902\u5906\u590B\u590A\u5908\u590E\u3185" +
        "\u3184\u1A85\u5A85\u0A84\u1A84\u5A84\u192A\u1932\u193B\u193A\u193D\u1923\u1926\u1927\u192B\u192D\u1912" +
        "\u191B\u1913\u1915\u1917\u191A\u1916\u1921\u191D\u191E\u1902\u1906\u190B\u190A\u190E");

    // https://download.nvidia.com/XFree86/Linux-x86_64/555.58/README/supportedchips.html
    private static ReadOnlySpan<ushort> NvidiaBlacklist => MemoryMarshal.Cast<char, ushort>(
        /* Kepler */ "\u0FC6\u0FC8\u0FC9\u0FCD\u0FCE\u0FD1\u0FD2\u0FD3\u0FD4\u0FD5\u0FD8\u0FD9\u0FDF\u0FE0\u0FE1" +
        "\u0FE2\u0FE3\u0FE4\u0FE9\u0FEA\u0FEC\u0FED\u0FEE\u0FF6\u0FF8\u0FF9\u0FFA\u0FFB\u0FFC\u0FFD\u0FFE\u0FFF" +
        "\u1001\u1004\u1005\u1007\u1008\u100A\u100C\u1021\u1022\u1023\u1024\u1026\u1027\u1028\u1029\u102A\u102D" +
        "\u103A\u103C\u1180\u1183\u1184\u1185\u1185\u1187\u1188\u1189\u1189\u118A\u118E\u118F\u1193\u1194\u1195" +
        "\u1198\u1199\u1199\u119A\u119D\u119E\u119F\u11A0\u11A1\u11A2\u11A3\u11A7\u11B4\u11B6\u11B7\u11B8\u11BA" +
        "\u11BC\u11BD\u11BE\u11C0\u11C2\u11C3\u11C4\u11C5\u11C6\u11C8\u11CB\u11E0\u11E1\u11E2\u11E3\u11E3\u11FA" +
        "\u11FC\u1280\u1281\u1282\u1284\u1286\u1287\u1288\u1289\u128B\u1290\u1290\u1291\u1292\u1292\u1293\u1295" +
        "\u1295\u1296\u1298\u1299\u1299\u129A\u12B9\u12BA" +
        /* Maxwell */ "\u1340\u1341\u1344\u1346\u1347\u1348\u1349\u134B\u134D\u134E\u134F\u137A\u137B\u1380" +
        "\u1381\u1382\u1390\u1391\u1392\u1393\u1398\u1399\u139A\u139B\u139C\u139D\u13B0\u13B1\u13B2\u13B3\u13B4" +
        "\u13B6\u13B9\u13BA\u13BB\u13BC\u13C0\u13C2\u13D7\u13D8\u13D9\u13DA\u13F0\u13F1\u13F2\u13F3\u13F8\u13F9" +
        "\u13FA\u13FB\u1401\u1402\u1406\u1407\u1427\u1430\u1431\u1436\u1617\u1618\u1619\u161A\u1667\u174D\u174E" +
        "\u179C\u17C2\u17C8\u17F0\u17F1\u17FD");

    private static readonly Lock _dxgiLock = new();

    private static IDXGIFactory4? CreateDxgiFactory()
    {
        try
        {
            var hr = PInvoke.CreateDXGIFactory2(0, typeof(IDXGIFactory4).GUID, out var comObj);
            if (hr.Failed)
            {
                return null;
            }

            if (comObj is IDXGIFactory4 factory)
            {
                return factory;
            }

            if (comObj is not null && Marshal.IsComObject(comObj))
            {
                Marshal.ReleaseComObject(comObj);
            }

            return null;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to create DXGI factory");
            return null;
        }
    }

    public static List<GpuOption> GetGpuOptions()
    {
        // 串行化 DXGI 枚举与 D3D12 设备探测，降低多卡/第三方 Overlay 钩子并发调用引发的驱动异常风险，
        // 同时保持每次在锁内局部创建与释放工厂，避免跨线程套间长期缓存 RCW
        lock (_dxgiLock)
        {
            var factory = CreateDxgiFactory();

            if (factory == null)
            {
                return [Disable];
            }

            uint i = 0;

            var options = new List<GpuOption>() { Disable };
            Dictionary<ulong, string?>? pathsByLuid = null;

            try
            {
                while (true)
                {
                    var index = i;
                    IDXGIAdapter1? adapter = null;
                    try
                    {
                        var hr = factory.EnumAdapters1(index, out adapter);
                        if (hr.Failed || adapter is null)
                        {
                            break;
                        }

                        i++;

                        var desc = adapter.GetDesc1();
                        if (((uint)desc.Flags & (uint)DXGI_ADAPTER_FLAG.DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
                        {
                            // skip software device
                            continue;
                        }

                        var instancePath = GetAdapterInstancePath(desc.AdapterLuid, ref pathsByLuid);
                        var driverInfo = GetGpuDriverInformation(desc.Description.ToString(), instancePath);

                        if (!CheckD3D12Support(adapter, requireFl12: false)
                            || (instancePath != null && IsIndirectDisplayAdapter(instancePath)))
                        {
                            // skip adapters without D3D12 support (onnxruntime uses FL 11_0 for device creation)
                            // and virtual adapters (streaming/RDP); a single adapter can be enumerated several times
                            // with only some of the copies accepting device creation, so listing the rejected ones
                            // would fill the list with duplicates; when the system default adapter is among them,
                            // it is still listed as disabled so that the user can see which adapter the system picked
                            if (index == 0)
                            {
                                options.Add(new SystemDefaultOption(driverInfo) { IsUnavailable = true });
                            }

                            continue;
                        }

                        var deprecated = IsGpuDeprecated(adapter, ref desc, instancePath, driverInfo);

                        if (index == 0)
                        {
                            options.Add(new SystemDefaultOption(driverInfo) { IsDeprecated = deprecated });
                        }

                        var opt = new SpecificGpuOption(index, desc, instancePath ?? string.Empty, driverInfo) { IsDeprecated = deprecated };

                        options.Add(opt);
                    }
                    catch (Exception ex)
                    {
                        _logger.Warning(ex, "Failed to inspect DXGI adapter at index {Index}", index);
                        if (adapter is null)
                        {
                            break;
                        }
                    }
                    finally
                    {
                        if (adapter is not null && Marshal.IsComObject(adapter))
                        {
                            Marshal.ReleaseComObject(adapter);
                        }
                    }
                }
            }
            finally
            {
                if (Marshal.IsComObject(factory))
                {
                    Marshal.ReleaseComObject(factory);
                }
            }

            if (i == 0)
            {
                return [Disable];
            }

            // show index if multiple adapters with same name installed
            var counter = new Dictionary<string, int>();
            foreach (var option in options.OfType<SpecificGpuOption>())
            {
                counter[option.GpuInfo.Description] = counter.GetValueOrDefault(option.GpuInfo.Description, 0) + 1;
            }

            foreach (var option in options.OfType<SpecificGpuOption>())
            {
                if (counter.GetValueOrDefault(option.GpuInfo.Description, 0) > 1)
                {
                    option.ShowIndex = true;
                }
            }

            return options;
        }
    }

    private static bool CheckD3D12Support(IDXGIAdapter1 adapter, bool requireFl12 = false)
    {
        try
        {
            // using the same feature level as onnxruntime does
            var hr = D3D12CreateDevice(adapter, requireFl12 ? D3D_FEATURE_LEVEL.D3D_FEATURE_LEVEL_12_0 : D3D_FEATURE_LEVEL.D3D_FEATURE_LEVEL_11_0, typeof(ID3D12Device).GUID, 0);

            return hr == HRESULT.S_FALSE;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "D3D12CreateDevice check failed (requireFl12: {RequireFl12})", requireFl12);
            return false;
        }

        [DllImport("d3d12.dll", ExactSpelling = true)]
        static extern HRESULT D3D12CreateDevice([MarshalAs(UnmanagedType.IUnknown)] object pAdapter, D3D_FEATURE_LEVEL minimumFeatureLevel, in Guid riid, nint ppDevice);
    }

    private static string? GetAdapterInstancePath(LUID luid, ref Dictionary<ulong, string?>? pathsByLuid)
    {
        var path = GetDisplayConfigInstancePath(luid);
        if (!string.IsNullOrEmpty(path))
        {
            return path;
        }

        // 无直连输出的独显可能没有显示接口路径。只在本轮枚举首次失败时查询 PnP，避免跨设备变更复用 LUID。
        pathsByLuid ??= GetDisplayDevicePathsByLuid();
        return pathsByLuid.GetValueOrDefault(unchecked((ulong)luid.AsLong()));
    }

    private static unsafe string? GetDisplayConfigInstancePath(LUID luid)
    {
        try
        {
            var req = new DISPLAYCONFIG_ADAPTER_NAME {
                header = new DISPLAYCONFIG_DEVICE_INFO_HEADER {
                    size = (uint)sizeof(DISPLAYCONFIG_ADAPTER_NAME),
                    adapterId = luid,
                    id = 0,
                    type = DISPLAYCONFIG_DEVICE_INFO_TYPE.DISPLAYCONFIG_DEVICE_INFO_GET_ADAPTER_NAME,
                },
            };

            if (PInvoke.DisplayConfigGetDeviceInfo(ref req.header) != 0)
            {
                return null;
            }

            var interfacePath = req.adapterDevicePath.ToString();
            uint size = 0;
            var err = PInvoke.CM_Get_Device_Interface_Property(interfacePath, PInvoke.DEVPKEY_Device_InstanceId, out var type, Span<byte>.Empty, ref size, 0);

            if (err != CONFIGRET.CR_BUFFER_SMALL)
            {
                return null;
            }

            if (type != DEVPROPTYPE.DEVPROP_TYPE_STRING)
            {
                return null;
            }

            var buf = ArrayPool<byte>.Shared.Rent((int)size);
            string? result;

            try
            {
                err = PInvoke.CM_Get_Device_Interface_Property(interfacePath, PInvoke.DEVPKEY_Device_InstanceId, out _, buf.AsSpan(0, (int)size), ref size, 0);
                if (err != CONFIGRET.CR_SUCCESS)
                {
                    return null;
                }

                var cch = (int)(size / 2) - 1;
                fixed (byte* ptr = buf)
                {
                    result = Marshal.PtrToStringUni((nint)ptr, cch);
                }
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(buf);
            }

            return result;
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to query display adapter instance path for LUID ({LowPart}, {HighPart})", luid.LowPart, luid.HighPart);
            return null;
        }
    }

    private static unsafe char[] GetPresentDisplayDeviceIds()
    {
        const uint flags = PInvoke.CM_GETIDLIST_FILTER_CLASS | PInvoke.CM_GETIDLIST_FILTER_PRESENT;
        var filter = PInvoke.GUID_DEVCLASS_DISPLAY.ToString("B");

        // 两次调用之间若有设备接入，重新获取一次缓冲区长度。
        const int MaxAttempts = 2;
        for (int attempt = 1; attempt <= MaxAttempts; ++attempt)
        {
            var result = PInvoke.CM_Get_Device_ID_List_Size(out uint length, filter, flags);
            if (result != CONFIGRET.CR_SUCCESS)
            {
                _logger.Debug("CM_Get_Device_ID_List_Size failed for present display devices with status {Status}", result);
                return [];
            }

            if (length <= 1)
            {
                return [];
            }

            var ids = new char[length];
            fixed (char* buffer = ids)
            {
                result = PInvoke.CM_Get_Device_ID_List(filter, buffer, length, flags);
            }

            if (result == CONFIGRET.CR_SUCCESS)
            {
                return ids;
            }

            if (result != CONFIGRET.CR_BUFFER_SMALL || attempt == MaxAttempts)
            {
                _logger.Debug("CM_Get_Device_ID_List failed for present display devices with status {Status}", result);
                break;
            }
        }

        return [];
    }

    private static unsafe Dictionary<ulong, string?> GetDisplayDevicePathsByLuid()
    {
        Dictionary<ulong, string?> paths = [];
        try
        {
            Span<byte> value = stackalloc byte[sizeof(ulong)];
            ReadOnlySpan<char> list = GetPresentDisplayDeviceIds();
            foreach (var range in list.Split('\0'))
            {
                var id = list[range];
                if (id.IsEmpty)
                {
                    break;
                }

                uint devInst;
                fixed (char* ptr = id)
                {
                    if (PInvoke.CM_Locate_DevNode(out devInst, ptr, CM_LOCATE_DEVNODE_FLAGS.CM_LOCATE_DEVNODE_NORMAL) != CONFIGRET.CR_SUCCESS)
                    {
                        continue;
                    }
                }

                uint size = sizeof(ulong);
                if (PInvoke.CM_Get_DevNode_Property(devInst, _gpuLuidKey, out var type, value, ref size, 0) != CONFIGRET.CR_SUCCESS ||
                    type != DEVPROPTYPE.DEVPROP_TYPE_UINT64 || size != sizeof(ulong))
                {
                    continue;
                }

                // 多个设备节点共用同一 LUID 时无法唯一确定驱动。
                var luid = MemoryMarshal.Read<ulong>(value);
                if (luid != 0 && !paths.TryAdd(luid, id.ToString()))
                {
                    paths[luid] = null;
                }
            }
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to query display device LUIDs");
            paths.Clear();
        }

        return paths;
    }

    private static bool IsIndirectDisplayAdapter(string instancePath)
    {
        try
        {
            using var registryKey = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\" + instancePath, false);

            var upperFilters = registryKey?.GetValue("UpperFilters");

            switch (upperFilters)
            {
                case null:
                    return false;
                case string[] sa:
                    return sa.Any(s => s.Equals("IndirectKmd", StringComparison.InvariantCultureIgnoreCase));
            }
        }
        catch (Exception ex)
        {
            _logger.Debug(ex, "Failed to inspect UpperFilters registry key for display adapter {InstancePath}", instancePath);
        }

        return false;
    }

    private static unsafe GpuDriverInformation GetGpuDriverInformation(string description, string? instancePath)
    {
        if (instancePath == null)
        {
            return new(description, null, null);
        }

        try
        {
            uint devInst;

            fixed (char* ptr = instancePath)
            {
                var err2 = PInvoke.CM_Locate_DevNode(out devInst, ptr, CM_LOCATE_DEVNODE_FLAGS.CM_LOCATE_DEVNODE_NORMAL);

                if (err2 != CONFIGRET.CR_SUCCESS)
                {
                    return new(description, null, null);
                }
            }

            System.Runtime.InteropServices.ComTypes.FILETIME ft;
            uint size = (uint)sizeof(System.Runtime.InteropServices.ComTypes.FILETIME);

            var ftSpan = new Span<byte>(&ft, (int)size);
            var err = PInvoke.CM_Get_DevNode_Property(devInst, PInvoke.DEVPKEY_Device_DriverDate, out _, ftSpan, ref size, 0);

            if (err != CONFIGRET.CR_SUCCESS)
            {
                return new(description, null, null);
            }

            var driverDate = ft.ToDateTime().Date;

            size = 0;
            err = PInvoke.CM_Get_DevNode_Property(devInst, PInvoke.DEVPKEY_Device_DriverVersion, out var type, Span<byte>.Empty, ref size, 0);

            if (err != CONFIGRET.CR_BUFFER_SMALL || type != DEVPROPTYPE.DEVPROP_TYPE_STRING || size < sizeof(char))
            {
                return new(description, null, driverDate);
            }

            var buf = new byte[size];
            string? driverVersion;
            err = PInvoke.CM_Get_DevNode_Property(devInst, PInvoke.DEVPKEY_Device_DriverVersion, out _, buf.AsSpan(), ref size, 0);
            if (err != CONFIGRET.CR_SUCCESS || size < sizeof(char))
            {
                return new(description, null, driverDate);
            }

            var cch = (int)(size / sizeof(char));
            fixed (byte* ptr = buf)
            {
                driverVersion = Marshal.PtrToStringUni((nint)ptr, cch).TrimEnd('\0');
            }

            return new(description, driverVersion, driverDate);
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to read GPU driver info for {Description}", description);
            return new(description, null, null);
        }
    }

    private static bool IsGpuDeprecated(IDXGIAdapter1 adapter, ref DXGI_ADAPTER_DESC1 desc, string? instancePath, GpuDriverInformation driverInfo)
    {
        // reject GPUs without native D3D12 support (FL 12_0)
        if (!CheckD3D12Support(adapter, requireFl12: true))
        {
            return true;
        }

        // reject drivers that predates DirectML (released alongside with Windows 10 1903, i.e. 2019-05-21)
        if (instancePath != null)
        {
            var devDate = driverInfo.DriverDate;
            if (devDate.HasValue && devDate.Value < new DateTime(2019, 5, 21))
            {
                return true;
            }
        }

        // reject legacy GPUs
        // since we filtered GPUs without FL 12_0, only a few generations will be listed here
        // Intel: pre-Xe (Gen9, Gen11)
        // AMD: pre-Polaris (Sea Islands, Volcanic Islands, Arctic Islands)
        // NVIDIA: maybe pre-Pascal? (Kepler, Maxwell)
        ReadOnlySpan<ushort> devIdBlacklist = desc.VendorId switch {
            0x8086 => IntelBlacklist,
            0x1002 => AmdBlacklist,
            0x10de => NvidiaBlacklist,
            _ => default,
        };

        return devIdBlacklist.Contains((ushort)desc.DeviceId);
    }

    /// <summary>
    /// Selects the initial GPU for a newly created performance configuration: keeps the system default
    /// GPU when usable, otherwise picks the first usable adapter, or disables GPU acceleration when none
    /// is usable. Operates only on the passed instance without accessing <see cref="ConfigFactory.Root"/>.
    /// </summary>
    /// <param name="performance">The newly created performance configuration to initialize.</param>
    internal static void ApplyInitialSelection(Performance performance)
    {
        try
        {
            var options = GetGpuOptions();
            if (options.OfType<SystemDefaultOption>().Any(o => !o.IsUnavailable && !o.IsDeprecated))
            {
                return;
            }

            var firstAvailable = options.OfType<SpecificGpuOption>().FirstOrDefault(o => !o.IsUnavailable && !o.IsDeprecated);
            if (firstAvailable is not null)
            {
                performance.UseGpu = true;
                performance.GpuDescription = firstAvailable.GpuInfo.Description;
                performance.GpuInstancePath = firstAvailable.InstancePath;
                return;
            }

            performance.UseGpu = false;
            performance.GpuDescription = string.Empty;
            performance.GpuInstancePath = string.Empty;
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to determine initial GPU selection; keeping default configuration");
        }
    }

    /// <summary>
    /// The selection resolved from the configuration and the usability of the adapters.
    /// </summary>
    /// <param name="Option">The option that takes effect.</param>
    /// <param name="UnusableDefault">
    /// The system default adapter when it exists but is not selectable, so that the selection falls back to
    /// <see cref="Disable"/>; <c>null</c> in every other case.
    /// </param>
    public sealed record GpuSelection(GpuOption Option, SystemDefaultOption? UnusableDefault);

    internal static GpuSelection ResolveCurrent(IEnumerable<GpuOption>? availableOptions)
    {
        if (!ConfigFactory.Root.Gui.Performance.UseGpu)
        {
            return new(Disable, null);
        }

        var preferredGpuInstancePath = ConfigFactory.Root.Gui.Performance.GpuInstancePath;
        var preferredGpuDescription = ConfigFactory.Root.Gui.Performance.GpuDescription;

        var options = availableOptions ?? GetGpuOptions();

        var result = options.OfType<SystemDefaultOption>().FirstOrDefault(Disable);
        result = FindMatchingSpecificGpu(options, preferredGpuInstancePath, preferredGpuDescription) ?? result;

        // the system default adapter is picked by the system rather than the user, so an unusable one is
        // not used; an explicitly selected deprecated adapter is kept and reported by the caller instead
        if (result is SystemDefaultOption systemDefault && !systemDefault.IsSelectable)
        {
            return new(Disable, systemDefault);
        }

        return new(result, null);
    }

    /// <summary>
    /// Re-enumerates DXGI adapters to refresh the live LUID and driver information for the given GPU option,
    /// avoiding stale cached LUIDs after a graphics driver hot update.
    /// </summary>
    /// <param name="option">The GPU option to refresh.</param>
    /// <returns>The refreshed GPU option, or the original option when disabled or no matching adapter is found.</returns>
    internal static GpuOption RefreshOption(GpuOption option)
    {
        if (option is DisableOption)
        {
            return option;
        }

        try
        {
            var options = GetGpuOptions();
            if (option is SystemDefaultOption)
            {
                return options.OfType<SystemDefaultOption>().FirstOrDefault() ?? option;
            }

            if (option is SpecificGpuOption specific)
            {
                var fallbackDescription = string.IsNullOrEmpty(specific.InstancePath)
                    ? specific.GpuInfo.Description
                    : null;
                return FindMatchingSpecificGpu(options, specific.InstancePath, fallbackDescription) ?? option;
            }
        }
        catch (Exception ex)
        {
            _logger.Warning(ex, "Failed to refresh GPU option; keeping cached selection");
        }

        return option;
    }

    private static SpecificGpuOption? FindMatchingSpecificGpu(
        IEnumerable<GpuOption> options,
        string? instancePath,
        string? description)
    {
        if (!string.IsNullOrEmpty(instancePath))
        {
            var matched = options.OfType<SpecificGpuOption>()
                .FirstOrDefault(x => string.Equals(x.InstancePath, instancePath, StringComparison.Ordinal));
            if (matched is not null)
            {
                return matched;
            }
        }

        if (!string.IsNullOrEmpty(description))
        {
            return options.OfType<SpecificGpuOption>()
                .FirstOrDefault(x => string.Equals(x.GpuInfo.Description, description, StringComparison.OrdinalIgnoreCase));
        }

        return null;
    }

    public static void SetCurrent(GpuOption option)
    {
        switch (option)
        {
            case DisableOption:
                ConfigFactory.Root.Gui.Performance.UseGpu = false;
                ConfigFactory.Root.Gui.Performance.GpuDescription = string.Empty;
                ConfigFactory.Root.Gui.Performance.GpuInstancePath = string.Empty;
                break;
            case SystemDefaultOption:
                ConfigFactory.Root.Gui.Performance.UseGpu = true;
                ConfigFactory.Root.Gui.Performance.GpuDescription = string.Empty;
                ConfigFactory.Root.Gui.Performance.GpuInstancePath = string.Empty;
                break;
            case SpecificGpuOption x:
                ConfigFactory.Root.Gui.Performance.UseGpu = true;
                ConfigFactory.Root.Gui.Performance.GpuDescription = x.GpuInfo.Description;
                ConfigFactory.Root.Gui.Performance.GpuInstancePath = x.InstancePath;
                break;
        }
    }

    public record GpuDriverInformation(string Description, string? DriverVersion, DateTime? DriverDate);

    /// <summary>
    /// Gets a value indicating whether the adapter is deprecated, i.e. known to have compatibility issues
    /// with GPU inference; selectable only when <see cref="AllowDeprecatedGpu"/> is set.
    /// </summary>
    public bool IsDeprecated { get; internal set; }

    /// <summary>
    /// Gets a value indicating whether no inference device can be created on the adapter at all.
    /// Only the system default option carries this state, since every other adapter in this state is not listed.
    /// </summary>
    public bool IsUnavailable { get; internal set; }

    /// <summary>
    /// Gets a value indicating whether the adapter can be selected for GPU inference.
    /// </summary>
    public bool IsSelectable => !IsUnavailable && (!IsDeprecated || AllowDeprecatedGpu);

    public class DisableOption : GpuOption
    {
        public static DisableOption Instance { get; } = new();

        private DisableOption()
        {
        }

        public override bool Equals(object? obj)
        {
            return obj is DisableOption;
        }

        public override int GetHashCode() => typeof(DisableOption).GetHashCode();

        public override string ToString() => LocalizationHelper.GetString("Settings.Performance.Gpu.Disable");
    }

    public abstract class EnableOption : GpuOption
    {
        public abstract uint Index { get; }

        public abstract GpuDriverInformation GpuInfo { get; }

        public virtual string DeviceSelector => Index.ToString(CultureInfo.InvariantCulture);
    }

    public class SystemDefaultOption(GpuDriverInformation info) : EnableOption
    {
        public override uint Index => 0;

        public override GpuDriverInformation GpuInfo { get; } = info;

        public override bool Equals(object? obj)
        {
            return obj is SystemDefaultOption;
        }

        public override int GetHashCode() => typeof(SystemDefaultOption).GetHashCode();

        public override string ToString() => LocalizationHelper.GetString("Settings.Performance.Gpu.SystemDefault") + $" ({GpuInfo.Description})";
    }

    public class SpecificGpuOption : EnableOption
    {
        private readonly DXGI_ADAPTER_DESC1 _description;
        private readonly uint _index;
        private readonly string _instancePath;

        public override GpuDriverInformation GpuInfo { get; }

        public bool ShowIndex { get; set; }

        internal SpecificGpuOption(uint index, DXGI_ADAPTER_DESC1 description, string instancePath, GpuDriverInformation info)
        {
            _index = index;
            _description = description;
            _instancePath = instancePath;
            GpuInfo = info;
        }

        public override uint Index => _index;

        public override string DeviceSelector =>
            $"luid:{unchecked((ulong)_description.AdapterLuid.AsLong()).ToString("X16", CultureInfo.InvariantCulture)}";

        public string InstancePath => _instancePath;

        public override bool Equals(object? obj)
        {
            if (obj is SpecificGpuOption x)
            {
                return x._description.AdapterLuid.AsLong() == _description.AdapterLuid.AsLong();
            }

            return false;
        }

        public override int GetHashCode() => HashCode.Combine(typeof(SpecificGpuOption), _description.AdapterLuid.AsLong());

        public override string ToString() => ShowIndex ? $"{GpuInfo.Description} (GPU {_index})" : GpuInfo.Description;
    }
}
