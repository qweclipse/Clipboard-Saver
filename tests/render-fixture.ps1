# Uses the same off-screen UI fixture and instrumentation for both release builds.
function Render-Measure([IntPtr]$Window,[scriptblock]$Run) {
    [FixtureWindow]::Flush($Window)
    Assert-Fixture ([FixtureWindow]::Message($Window,0x8074,0) -eq 1) 'Cannot count settings paint messages.'
    $p.Refresh()
    $started=$p.TotalProcessorTime.TotalMilliseconds
    $clock=[Diagnostics.Stopwatch]::StartNew()
    try { & $Run } finally {
        $p.Refresh()
        $script:renderSample=[ordered]@{
            Layouts=[FixtureWindow]::Message($Window,0x8074,1)
            LayoutUs=[FixtureWindow]::Message($Window,0x8074,2)
            ParentPaint=[FixtureWindow]::Message($Window,0x8074,3)
            ChildPaint=[FixtureWindow]::Message($Window,0x8074,5)
            ChildErase=[FixtureWindow]::Message($Window,0x8074,6)
            CpuMs=$p.TotalProcessorTime.TotalMilliseconds-$started
            WallMs=[Math]::Round($clock.Elapsed.TotalMilliseconds,2)
            Memory=Sample $p
        }
    }
}
function Render-Dpi([IntPtr]$Main,[IntPtr]$Window,[int]$Dpi,[int]$Width,[int]$Height) {
    [FixtureWindow]::Message($main,0x8067,($Dpi+65536),($Width+$Height*65536)) | Out-Null
    [FixtureWindow]::Flush($Window)
}
function Select-RenderTab([IntPtr]$Window,[int]$Tab) {
    [FixtureWindow]::Message($Window,0x0111,$Tab) | Out-Null
    [FixtureWindow]::Flush($Window)
}
function Record-Overlaps([IntPtr]$Window,[string]$Context) {
    foreach ($overlap in [FixtureWindow]::Overlaps($Window)) {
        $script:renderCollisions.Add("$Context $overlap")
    }
}
function Drive-Wheel([IntPtr]$Window,[int]$Delta) {
    [FixtureWindow]::Message($Window,0x020A,(($Delta -band 65535)*65536L)) | Out-Null
}
function Start-RenderWizard([int]$Language,[int]$Theme) {
    @('[ClipboardSaver]','schema=4','setupComplete=0',"uiLanguage=$Language","theme=$Theme",
        "logFolder=$logDir","folder=$exportDir") | Set-Content -Encoding Unicode -LiteralPath $ini
    Start-Fixture $Language $Theme -KeepConfig
}
$script:renderCollisions=[System.Collections.Generic.List[string]]::new()
$result.Profiles=[ordered]@{}
foreach ($lang in 0,1) {
    $theme=2-$lang
    $mode=if ($lang) { 'en-light' } else { 'ru-dark' }
    $p=Start-Fixture $lang $theme
    $main=Main-Window $p
    [FixtureWindow]::Message($main,0x8014) | Out-Null
    [FixtureWindow]::Message($main,0x0111,105) | Out-Null
    $options=Wait-For {
        $candidate=[FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id)
        if ([FixtureWindow]::GetDlgItem($candidate,507) -ne [IntPtr]::Zero) { $candidate }
    } 'settings rendering'
    foreach ($dpi in 96,120,144,192) {
        Render-Dpi $main $options $dpi ([int](820*$dpi/96)) ([int](476*$dpi/96))
        foreach ($sectionId in 500..509) {
            Select-RenderTab $options $sectionId
            $tab=[FixtureWindow]::GetDlgItem($options,$sectionId)
            $footer=[FixtureWindow]::GetDlgItem($options,435)
            $fixedTab=[FixtureWindow]::Position($tab)
            $fixedFooter=[FixtureWindow]::Position($footer)
            foreach ($step in 0..9) {
                $delta=if ($step -eq 9) {2400} elseif ($step%3 -eq 2) {120} else {-180}
                Drive-Wheel $options $delta
                [FixtureWindow]::Flush($options)
                Record-Overlaps $options "$mode DPI=$dpi tab=$sectionId step=$step"
                Assert-Fixture ([FixtureWindow]::Position($tab) -eq $fixedTab -and
                    [FixtureWindow]::Position($footer) -eq $fixedFooter) 'Scrolling moved the fixed tabs or footer.'
                if (!$RenderBaseline -and $sectionId -eq 507 -and $dpi -eq 120 -and $step -in 0,2,5,9) {
                    Snapshot $options "render-interface-$mode-$step"
                }
            }
        }
    }
    Select-RenderTab $options 507
    Render-Dpi $main $options 96 774 425
    $bar=[FixtureWindow]::GetDlgItem($options,670)
    $field=[FixtureWindow]::GetDlgItem($options,605)
    Assert-Fixture ([FixtureWindow]::Visible($bar)) 'Interface page cannot scroll.'
    Render-Measure $options {
        foreach ($i in 1..30) {
            Drive-Wheel $options (-120)
            [FixtureWindow]::Flush($options)
        }
        foreach ($i in 1..30) {
            Drive-Wheel $options 120
            [FixtureWindow]::Flush($options)
        }
    }
    $result.Profiles["Scroll-$mode"]=$script:renderSample
    if (!$RenderBaseline) {
        Assert-Fixture ($script:renderSample.Layouts -eq 0) 'Scrolling performed a full layout.'
        [FixtureWindow]::Message($options,0x0115,6) | Out-Null
        [FixtureWindow]::Flush($options)
        Assert-Fixture ([FixtureWindow]::Message($options,0x8074,7) -eq 1) 'The scroll update failed to invalidate exactly the content viewport.'
        [FixtureWindow]::Message($options,0x0115,6) | Out-Null
        [FixtureWindow]::Flush($options)
        Assert-Fixture ([FixtureWindow]::Message($options,0x8074,8) -eq 3) 'Keyboard focus or the unique selected-tab fill was not rendered.'
    }
    $initialTrackField=[FixtureWindow]::Position($field)
    [FixtureWindow]::Message($bar,0x0201,1,(12*65536+6)) | Out-Null
    [FixtureWindow]::Message($bar,0x0200,1,(158*65536+6)) | Out-Null
    [FixtureWindow]::Message($bar,0x0202,0,(158*65536+6)) | Out-Null
    [FixtureWindow]::Flush($options)
    Assert-Fixture ([FixtureWindow]::Position($field) -ne $initialTrackField -or
        ![FixtureWindow]::Visible($field)) 'Scrollbar drag did not move the content.'
    $delay=[FixtureWindow]::GetDlgItem($options,603)
    [FixtureWindow]::Message($options,0x0115,6) | Out-Null
    [FixtureWindow]::Flush($options)
    $delayBefore=[FixtureWindow]::Position($delay)
    Drive-Wheel $delay (-120)
    [FixtureWindow]::Flush($options)
    $delayAfter=[FixtureWindow]::Position($delay)
    if (!$RenderBaseline) { Assert-Fixture ($delayBefore -ne $delayAfter) 'Wheel over the closed combo did not scroll the page.' }
    Render-Measure $options {
        foreach ($i in 1..12) {
            Select-RenderTab $options 500
            Select-RenderTab $options 507
        }
    }
    $result.Profiles["Tabs-$mode"]=$script:renderSample
    $tab=[FixtureWindow]::GetDlgItem($options,500)
    Render-Measure $options {
        [FixtureWindow]::Message($tab,0x0200,0,655370) | Out-Null
        [FixtureWindow]::Flush($options)
        foreach ($i in 1..40) {
            [FixtureWindow]::Message($tab,0x0200,0,(655370+$i%8)) | Out-Null
            [FixtureWindow]::Flush($options)
        }
        [FixtureWindow]::Message($tab,0x02A3) | Out-Null
        [FixtureWindow]::Flush($options)
    }
    $result.Profiles["TabHover-$mode"]=$script:renderSample
    if (!$RenderBaseline) {
        Assert-Fixture ([FixtureWindow]::Message($options,0x8074,9) -eq 7) 'Tab hover does not invalidate exactly on enter and leave.'
    }
    $result.Profiles["Resize-$mode"]=Measure-Settings $p $options
    Stop-Fixture $p $main

    $p=Start-RenderWizard $lang $theme
    $main=Main-Window $p
    $wizard=Wait-For {
        $candidate=[FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id)
        if ([FixtureWindow]::GetDlgItem($candidate,750) -ne [IntPtr]::Zero) { $candidate }
    } 'wizard rendering'
    Render-Dpi $main $wizard 96 1064 780
    $preset=[FixtureWindow]::GetDlgItem($wizard,751)
    Render-Measure $wizard {
        [FixtureWindow]::Message($preset,0x0200,0,655370) | Out-Null
        [FixtureWindow]::Flush($wizard)
        foreach ($i in 1..40) {
            [FixtureWindow]::Message($preset,0x0200,0,(655370+$i%8)) | Out-Null
            [FixtureWindow]::Flush($wizard)
        }
        [FixtureWindow]::Message($preset,0x02A3) | Out-Null
        [FixtureWindow]::Flush($wizard)
    }
    $result.Profiles["PresetHover-$mode"]=$script:renderSample
    if (!$RenderBaseline) {
        $hoverState=[FixtureWindow]::Message($wizard,0x8074,9)
        Assert-Fixture ($script:renderSample.ChildPaint -le 3 -and $hoverState -eq 7) "Hover paints: $($script:renderSample.ChildPaint), enter/steady/leave mask: $hoverState."
    }
    foreach ($id in (750,751,752,751,750,752,751)) {
        Click-Choice $wizard $id
        [FixtureWindow]::Flush($wizard)
        $checked=@(750..752 | Where-Object {
            [FixtureWindow]::Message([FixtureWindow]::GetDlgItem($wizard,$_),0xF0) -eq 1
        })
        Assert-Fixture ($checked.Count -eq 1 -and $checked[0] -eq $id) 'More than one wizard card is selected.'
        Record-Overlaps $wizard "$mode wizard"
    }
    if (!$RenderBaseline) {
        $folder=[FixtureWindow]::GetDlgItem($wizard,419)
        [FixtureWindow]::SetText($folder,'C:\ClipboardSaver\Exports')
        Snapshot $wizard "render-wizard-$mode"
    }
    Stop-Fixture $p $main
}
$result.Overlaps=@($script:renderCollisions | Sort-Object -Unique)
$result.Status='PASS'
if (!$RenderBaseline -and $result.Overlaps.Count) {
    $result.Overlaps | Select-Object -First 20
    throw 'Unexpected overlapping controls.'
}
