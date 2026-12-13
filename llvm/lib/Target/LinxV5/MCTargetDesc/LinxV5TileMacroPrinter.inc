bool LinxV5InstPrinter::printTileMacroDisasm(const MCInst *MI,
                                             const MCSubtargetInfo &STI,
                                             raw_ostream &O) {
  if (MI->getNumOperands() < 4 ||
      llvm::any_of(*MI, [](const MCOperand &Op) { return !Op.isImm(); }))
    return false;
  unsigned FormIndex = MI->getOperand(0).getImm();
  if (FormIndex >= TileMacroFormCount)
    return false;
  const TileMacroFormDesc &Form = TileMacroForms[FormIndex];
  unsigned HeaderType = MI->getOperand(1).getImm();
  unsigned NumCommands = MI->getOperand(2).getImm();
  unsigned Compaction = MI->getOperand(3).getImm();
  if (Compaction > 1)
    return false;
  unsigned OperandIndex = 4;
  SmallVector<MCInst, 24> Commands;
  for (unsigned I = 0; I != NumCommands; ++I) {
    if (OperandIndex + 2 > MI->getNumOperands())
      return false;
    MCInst Command;
    Command.setOpcode(MI->getOperand(OperandIndex++).getImm());
    unsigned NumOperands = MI->getOperand(OperandIndex++).getImm();
    if (Command.getOpcode() >= MII.getNumOpcodes() ||
        NumOperands != MII.get(Command.getOpcode()).getNumOperands())
      return false;
    for (unsigned J = 0; J != NumOperands; ++J) {
      if (OperandIndex + 2 > MI->getNumOperands())
        return false;
      unsigned Kind = MI->getOperand(OperandIndex++).getImm();
      int64_t Value = MI->getOperand(OperandIndex++).getImm();
      if (Kind > 1 || (Kind == 1 && (Value <= 0 || Value >= MRI.getNumRegs())))
        return false;
      if ((MII.get(Command.getOpcode()).OpInfo[J].RegClass >= 0) != (Kind == 1))
        return false;
      Command.addOperand(Kind == 0 ? MCOperand::createImm(Value)
                                   : MCOperand::createReg(Value));
    }
    Commands.push_back(Command);
  }
  if (OperandIndex != MI->getNumOperands())
    return false;

  const MCInst *DATR = nullptr;
  const MCInst *FPATR = nullptr;
  const MCInst *Dims[3] = {nullptr, nullptr, nullptr};
  unsigned Pos = 0;
  // B.DATR/B.FPATR may follow the binders (e.g. the row-expand layout
  // selector); take the first of each anywhere in the command stream.
  for (const MCInst &Command : Commands) {
    if ((Command.getOpcode() == LinxV5::BDATR ||
         Command.getOpcode() == LinxV5::BDATR_EXEC_MASK) && !DATR)
      DATR = &Command;
    if (Command.getOpcode() == LinxV5::B_FPATR && !FPATR)
      FPATR = &Command;
    if (Command.getOpcode() == LinxV5::B_DIM ||
        Command.getOpcode() == LinxV5::C_B_DIMI) {
      unsigned Slot = Command.getOperand(0).getImm();
      if (Slot >= 3 || Dims[Slot])
        return false;
      Dims[Slot] = &Command;
    }
  }
  while (Pos < Commands.size() &&
         (Commands[Pos].getOpcode() == LinxV5::BDATR ||
          Commands[Pos].getOpcode() == LinxV5::BDATR_EXEC_MASK ||
          Commands[Pos].getOpcode() == LinxV5::B_FPATR))
    ++Pos;
  unsigned BodyEnd = Commands.size();
  if (BodyEnd && (Commands[BodyEnd - 1].getOpcode() == LinxV5::BSTOP ||
                  Commands[BodyEnd - 1].getOpcode() == LinxV5::BSTOP_C))
    --BodyEnd;
  const unsigned OperandStart = Pos;
  SmallVector<bool, 32> Consumed(BodyEnd, false);
  for (unsigned I = 0; I != OperandStart; ++I)
    Consumed[I] = true;
  for (unsigned I = OperandStart; I != BodyEnd; ++I)
    if (&Commands[I] == DATR || &Commands[I] == FPATR ||
        Commands[I].getOpcode() == LinxV5::B_DIM ||
        Commands[I].getOpcode() == LinxV5::C_B_DIMI)
      Consumed[I] = true;
  auto commandMatchesKind = [&](unsigned Position,
                                TileMacroCommandKind Kind) {
    if (Position >= BodyEnd || Consumed[Position])
      return false;
    unsigned Opcode = Commands[Position].getOpcode();
    if (Kind == TileMacroCommandKind::IOS)
      return Opcode == LinxV5::B_IOS;
    if (Kind == TileMacroCommandKind::IOR)
      return Opcode == LinxV5::B_IO;
    if (Kind == TileMacroCommandKind::ExecMask)
      return Opcode == LinxV5::B_IOR_EXEC_MASK ||
             Opcode == LinxV5::B_IOR_EXEC_MASK_DST;
    switch (Opcode) {
    case LinxV5::B_IOT_NoSrc_Dst:
    case LinxV5::B_IOT_OneSrc_Dst:
    case LinxV5::B_IOT_OneSrc_Dst_Reuse:
    case LinxV5::B_IOT_TwoSrc_Dst:
    case LinxV5::B_IOT_TwoSrc_Dst_Reuse0:
    case LinxV5::B_IOT_TwoSrc_Dst_Reuse1:
    case LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth:
    case LinxV5::B_IOT_OneSrc_NoDst:
    case LinxV5::B_IOT_OneSrc_NoDst_Reuse:
    case LinxV5::B_IOT_TwoSrc_NoDst:
    case LinxV5::B_IOT_TwoSrc_NoDst_Reuse0:
    case LinxV5::B_IOT_TwoSrc_NoDst_Reuse1:
    case LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth:
      return true;
    default:
      return false;
    }
  };
  auto findCommand = [&](TileMacroCommandKind Kind) {
    for (unsigned I = OperandStart; I != BodyEnd; ++I)
      if (commandMatchesKind(I, Kind))
        return I;
    return BodyEnd;
  };
  auto markConsumed = [&](unsigned Begin, unsigned End) {
    for (unsigned I = Begin; I != End; ++I)
      Consumed[I] = true;
  };

  struct RangeValue {
    bool Present = false;
    MCRegister Base = LinxV5::R0;
    unsigned Offset = 0;
    unsigned Init = 0;
    unsigned Last = 0;
    unsigned WriterSize = 0;
    unsigned SizeCode = 0;
  };
  struct BoundValue {
    bool Present = false;
    MCRegister Reg = LinxV5::R0;
    unsigned SharedID = 0;
    bool SharedReuse = false;
    unsigned SizeCode = 0;
    RangeValue Subview;
    RangeValue Assemble;
  };
  const unsigned MemberCount =
      sizeof(TileMacroBindingMembers) / sizeof(TileMacroBindingMembers[0]);
  std::vector<BoundValue> Members(MemberCount);

  auto bindingForMember =
      [&](unsigned MemberIndex) -> const TileMacroBindingDesc * {
    for (unsigned I = 0; I != Form.NumBindings; ++I) {
      const auto &Binding = TileMacroBindings[Form.FirstBinding + I];
      if (MemberIndex >= Binding.FirstMember &&
          MemberIndex < Binding.FirstMember + Binding.NumMembers)
        return &Binding;
    }
    return nullptr;
  };
  auto isLocalDestination = [&](TileMacroBindingKind Kind) {
    return Kind == TileMacroBindingKind::LocalDestination ||
           Kind == TileMacroBindingKind::PredicateTileDestination ||
           Kind == TileMacroBindingKind::PredicateCellDestination;
  };
  auto conditionEnabled = [&](StringRef Condition) {
    if (Condition.empty())
      return true;
    if (Condition == "DataType=U8")
      return HeaderType == LinxV5Op::DataType::U8;
    if (Condition == "AType requires MX scale")
      return LinxV5Op::matrixMXTypeNeedsScale(HeaderType);
    if (Condition == "BType requires MX scale") {
      unsigned Type = DATR ? DATR->getOperand(2).getImm() : HeaderType;
      return LinxV5Op::matrixMXTypeNeedsScale(Type);
    }
    if (!FPATR)
      return false;
    if (Condition == "RowMax&&RowMaxInit")
      return FPATR->getOperand(3).getImm() && FPATR->getOperand(5).getImm();
    if (Condition == "PreMode=vector")
      return LinxV5Op::tileMacroPreQuantVector(FPATR->getOperand(0).getImm());
    if (Condition == "PreMode=scalar")
      return LinxV5Op::tileMacroPreQuantScalar(FPATR->getOperand(0).getImm());
    if (Condition == "PostMode=vector")
      return FPATR->getOperand(1).getImm() == 3;
    if (Condition == "PostMode=scalar")
      return FPATR->getOperand(1).getImm() == 2;
    if (Condition == "RowMax")
      return FPATR->getOperand(3).getImm() != 0;
    if (Condition == "GroupMax")
      return FPATR->getOperand(4).getImm() != 0;
    if (Condition == "CScale")
      return FPATR->getOperand(9).getImm() != 0;
    return false;
  };

  unsigned CommonMask = 0xf;
  bool HaveMask = false;
  auto recordMask = [&](unsigned Mask) {
    if (!HaveMask) {
      HaveMask = true;
      CommonMask = Mask;
    }
  };
  auto decodeIOTForMacro =
      [&](const MCInst &Inst, SmallVectorImpl<MCRegister> &Sources,
          MCRegister &Destination, unsigned &DestinationSize) {
        switch (Inst.getOpcode()) {
        case LinxV5::B_IOT_NoSrc_Dst:
          Destination = Inst.getOperand(0).getReg();
          recordMask(Inst.getOperand(1).getImm());
          DestinationSize = Inst.getOperand(2).getImm();
          return true;
        case LinxV5::B_IOT_OneSrc_Dst:
        case LinxV5::B_IOT_OneSrc_Dst_Reuse:
          Destination = Inst.getOperand(0).getReg();
          recordMask(Inst.getOperand(1).getImm());
          DestinationSize = Inst.getOperand(2).getImm();
          Sources.push_back(Inst.getOperand(4).getReg());
          return true;
        case LinxV5::B_IOT_TwoSrc_Dst:
        case LinxV5::B_IOT_TwoSrc_Dst_Reuse0:
        case LinxV5::B_IOT_TwoSrc_Dst_Reuse1:
        case LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth:
          Destination = Inst.getOperand(0).getReg();
          recordMask(Inst.getOperand(1).getImm());
          DestinationSize = Inst.getOperand(2).getImm();
          Sources.push_back(Inst.getOperand(4).getReg());
          Sources.push_back(Inst.getOperand(5).getReg());
          return true;
        case LinxV5::B_IOT_OneSrc_NoDst:
        case LinxV5::B_IOT_OneSrc_NoDst_Reuse:
          recordMask(Inst.getOperand(0).getImm());
          Sources.push_back(Inst.getOperand(2).getReg());
          return true;
        case LinxV5::B_IOT_TwoSrc_NoDst:
        case LinxV5::B_IOT_TwoSrc_NoDst_Reuse0:
        case LinxV5::B_IOT_TwoSrc_NoDst_Reuse1:
        case LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth:
          recordMask(Inst.getOperand(0).getImm());
          Sources.push_back(Inst.getOperand(2).getReg());
          Sources.push_back(Inst.getOperand(3).getReg());
          return true;
        default:
          return false;
        }
      };
  auto captureRangeModifiers = [&](ArrayRef<unsigned> SourceMembers,
                                   int DestinationMember,
                                   unsigned &Position) -> bool {
    while (Position < BodyEnd) {
      const MCInst &Modifier = Commands[Position];
      if (Modifier.getOpcode() == LinxV5::B_SUBVIEW) {
        if (Modifier.getNumOperands() != 4)
          return false;
        unsigned SourceSelect = Modifier.getOperand(0).getImm();
        if (SourceSelect >= SourceMembers.size())
          return false;
        BoundValue &Value = Members[SourceMembers[SourceSelect]];
        if (Value.Subview.Present ||
            Modifier.getOperand(1).getReg() < LinxV5::R0 ||
            Modifier.getOperand(1).getReg() > LinxV5::R23 ||
            Modifier.getOperand(2).getImm() < 0 ||
            Modifier.getOperand(2).getImm() > 2047 ||
            Modifier.getOperand(3).getImm() == 0 ||
            Modifier.getOperand(3).getImm() > 12)
          return false;
        Value.Subview.Present = true;
        Value.Subview.Base = Modifier.getOperand(1).getReg();
        Value.Subview.Offset = Modifier.getOperand(2).getImm();
        Value.Subview.SizeCode = Modifier.getOperand(3).getImm();
        ++Position;
        continue;
      }
      if (Modifier.getOpcode() == LinxV5::B_ASSEMBLE &&
          (DestinationMember >= 0 ||
           llvm::any_of(SourceMembers, [&](unsigned Member) {
             return TileMacroBindingMembers[Member].ModifierFlags & 12;
           }))) {
        if (Modifier.getNumOperands() != 5)
          return false;
        int AssembleMember = DestinationMember;
        if (AssembleMember < 0)
          for (unsigned Member : SourceMembers)
            if (TileMacroBindingMembers[Member].ModifierFlags & 12) {
              AssembleMember = Member;
              break;
            }
        BoundValue &Value = Members[AssembleMember];
        if (Value.Assemble.Present ||
            Modifier.getOperand(2).getReg() < LinxV5::R0 ||
            Modifier.getOperand(2).getReg() > LinxV5::R23 ||
            Modifier.getOperand(3).getImm() < 0 ||
            Modifier.getOperand(3).getImm() > 2047 ||
            (DestinationMember >= 0 &&
             (Value.SizeCode == 0 || Value.SizeCode > 12)) ||
            (DestinationMember < 0 && Value.SizeCode != 0) ||
            Modifier.getOperand(0).getImm() > 1 ||
            Modifier.getOperand(1).getImm() > 1 ||
            Modifier.getOperand(4).getImm() > 12)
          return false;
        unsigned PhaseFlag = Modifier.getOperand(1).getImm() ? 8 : 4;
        if (DestinationMember < 0 &&
            !(TileMacroBindingMembers[AssembleMember].ModifierFlags &
              PhaseFlag))
          return false;
        Value.Assemble.Present = true;
        Value.Assemble.Base = Modifier.getOperand(2).getReg();
        Value.Assemble.Offset = Modifier.getOperand(3).getImm();
        Value.Assemble.Init = Modifier.getOperand(0).getImm();
        Value.Assemble.Last = Modifier.getOperand(1).getImm();
        Value.Assemble.WriterSize = Modifier.getOperand(4).getImm();
        ++Position;
        continue;
      }
      break;
    }
    return true;
  };
  for (unsigned C = 0; C != Form.NumCommands; ++C) {
    const auto &Expected = TileMacroCommands[Form.FirstCommand + C];
    SmallVector<unsigned, 8> Active;
    bool HasRequired = false;
    for (unsigned M = 0; M != Expected.NumMembers; ++M) {
      unsigned Member =
          TileMacroCommandMembers[Expected.FirstMember + M].BindingMember;
      const auto &Desc = TileMacroBindingMembers[Member];
      if (!Desc.Condition || conditionEnabled(Desc.Condition)) {
        Active.push_back(Member);
        HasRequired |= (!Desc.Optional && !Desc.Default) || Desc.Condition;
      }
    }
    if (Active.empty())
      continue;
    Pos = findCommand(Expected.Kind);
    if (Pos >= BodyEnd) {
      if (HasRequired)
        return false;
      continue;
    }
    if (Expected.Kind == TileMacroCommandKind::IOT) {
      // A compact B.IOT may carry several adjacent schema roles, such as the
      // MGATHER.MASK offset, predicate and destination. Merge those expected
      // roles; the decoder below accepts either one compact record or several
      // ordinary records.
      for (unsigned Next = C + 1;
           Compaction && Next != Form.NumCommands; ++Next) {
        const auto &Adjacent =
            TileMacroCommands[Form.FirstCommand + Next];
        if (StringRef(Form.FormID).contains("-range") ||
            Adjacent.Kind != TileMacroCommandKind::IOT)
          break;
        for (unsigned M = 0; M != Adjacent.NumMembers; ++M) {
          unsigned Member =
              TileMacroCommandMembers[Adjacent.FirstMember + M].BindingMember;
          const auto &Desc = TileMacroBindingMembers[Member];
          if (!Desc.Condition || conditionEnabled(Desc.Condition))
            Active.push_back(Member);
        }
        C = Next;
      }
      SmallVector<MCRegister, 2> Sources;
      MCRegister Destination = LinxV5::NoRegister;
      unsigned DestinationSize = 0;
      SmallVector<unsigned, 2> SourceMembers;
      int DestinationMember = -1;
      unsigned RequiredSources = 0;
      bool RequiredDestination = false;
      for (unsigned Member : Active) {
        const auto *Binding = bindingForMember(Member);
        if (Binding && isLocalDestination(Binding->Kind)) {
          DestinationMember = Member;
          RequiredDestination |= !TileMacroBindingMembers[Member].Optional;
        } else {
          SourceMembers.push_back(Member);
          RequiredSources += !TileMacroBindingMembers[Member].Optional ||
                             TileMacroBindingMembers[Member].Condition;
        }
      }
      unsigned SeenSources = 0;
      bool SeenDestination = false;
      do {
        Pos = findCommand(TileMacroCommandKind::IOT);
        if (Pos >= BodyEnd)
          break;
        Sources.clear();
        Destination = LinxV5::NoRegister;
        DestinationSize = 0;
        if (!decodeIOTForMacro(Commands[Pos], Sources, Destination,
                              DestinationSize))
          break;
        unsigned CommandStart = Pos++;
        SmallVector<unsigned, 2> RangeSources;
        for (MCRegister Source : Sources) {
          if (SeenSources >= SourceMembers.size())
            break;
          unsigned Member = SourceMembers[SeenSources++];
          Members[Member].Present = true;
          Members[Member].Reg = Source;
          RangeSources.push_back(Member);
        }
        int RangeDestination = -1;
        if (Destination != LinxV5::NoRegister && DestinationMember >= 0) {
          Members[DestinationMember].Present = true;
          Members[DestinationMember].Reg = Destination;
          Members[DestinationMember].SizeCode = DestinationSize;
          RangeDestination = DestinationMember;
          SeenDestination = true;
        }
        if (!captureRangeModifiers(RangeSources, RangeDestination, Pos))
          return false;
        markConsumed(CommandStart, Pos);
      } while (SeenSources < RequiredSources ||
               (RequiredDestination && !SeenDestination));
      if (SeenSources < RequiredSources ||
          (RequiredDestination && !SeenDestination))
        return false;
    } else if (Expected.Kind == TileMacroCommandKind::IOS) {
      for (unsigned Member : Active) {
        if (Pos >= BodyEnd || Commands[Pos].getOpcode() != LinxV5::B_IOS)
          break;
        Members[Member].Present = true;
        unsigned EncodedSharedID = Commands[Pos].getOperand(0).getImm();
        Members[Member].SharedID = EncodedSharedID & 0x3f;
        Members[Member].SharedReuse = (EncodedSharedID & 0x40) == 0;
        Members[Member].SizeCode = Commands[Pos].getOperand(2).getImm();
        bool Destination =
            bindingForMember(Member) &&
            bindingForMember(Member)->Kind ==
                TileMacroBindingKind::SharedDestination;
        if ((Destination && (Members[Member].SizeCode == 0 ||
                             Members[Member].SizeCode > 12)) ||
            (!Destination && Members[Member].SizeCode != 0))
          return false;
        recordMask(Commands[Pos].getOperand(1).getImm());
        unsigned CommandStart = Pos;
        ++Pos;
        SmallVector<unsigned, 1> RangeSources;
        int RangeDestination = -1;
        const auto *Binding = bindingForMember(Member);
        if (Binding && Binding->Kind == TileMacroBindingKind::SharedDestination)
          RangeDestination = Member;
        else
          RangeSources.push_back(Member);
        if (!captureRangeModifiers(RangeSources, RangeDestination, Pos))
          return false;
        markConsumed(CommandStart, Pos);
      }
    } else {
      if (!commandMatchesKind(Pos, Expected.Kind))
        continue;
      unsigned CommandStart = Pos;
      const MCInst &First = Commands[Pos++];
      for (unsigned Member : Active) {
        const auto &Desc = TileMacroBindingMembers[Member];
        unsigned Slot = Desc.Slot == TileMacroMemberSlot::RegDst    ? 0
                        : Desc.Slot == TileMacroMemberSlot::RegSrc0 ? 1
                        : Desc.Slot == TileMacroMemberSlot::RegSrc1 ? 2
                        : Desc.Slot == TileMacroMemberSlot::RegSrc2 ? 3
                                                                    : 4;
        MCRegister Reg = LinxV5::R0;
        bool SourceOnly = First.getOpcode() == LinxV5::B_IOR_EXEC_MASK;
        if (Slot < 4 && !(SourceOnly && Slot == 0))
          Reg = First.getOperand(SourceOnly ? Slot - 1 : Slot).getReg();
        else if (Pos < BodyEnd && Commands[Pos].getOpcode() == LinxV5::B_IO)
          Reg = Commands[Pos].getOperand(1).getReg();
        bool ExplicitZero = StringRef(Form.FormID).contains("-range") ||
            StringRef(Form.Spelling) == "TCI" ||
            (llvm::all_of(First, [](const MCOperand &Op) {
          return Op.isReg() && Op.getReg() == LinxV5::R0;
        }) && Member == Active.front());
        if (Reg != LinxV5::R0 || !Desc.Optional || Desc.Condition ||
            ExplicitZero) {
          Members[Member].Present = true;
          Members[Member].Reg = Reg;
        }
      }
      if (llvm::any_of(Active,
                       [&](unsigned Member) {
                         return TileMacroBindingMembers[Member].Slot ==
                                TileMacroMemberSlot::RegSrc3;
                       }) &&
          Pos < BodyEnd && Commands[Pos].getOpcode() == LinxV5::B_IO)
        ++Pos;
      markConsumed(CommandStart, Pos);
    }
    for (unsigned Member : Active) {
      const auto &Desc = TileMacroBindingMembers[Member];
      if (!Members[Member].Present &&
          ((!Desc.Optional && !Desc.Default) || Desc.Condition))
        return false;
    }
  }
  if (llvm::any_of(Consumed, [](bool Value) { return !Value; }))
    return false;

  struct DimValue {
    bool Present = false;
    bool Absolute = false;
    int64_t Value = 1;
    MCRegister Reg = LinxV5::R0;
    int64_t Offset = 0;
  };
  auto readDim = [&](unsigned Slot) {
    DimValue Value;
    if (!Dims[Slot])
      return Value;
    Value.Present = true;
    if (Dims[Slot]->getOpcode() == LinxV5::C_B_DIMI) {
      Value.Absolute = true;
      Value.Value = Dims[Slot]->getOperand(1).getImm();
    } else {
      Value.Reg = Dims[Slot]->getOperand(1).getReg();
      Value.Offset = Dims[Slot]->getOperand(2).getImm();
      if (Value.Reg == LinxV5::R0) {
        Value.Absolute = true;
        Value.Value = Value.Offset;
      }
    }
    return Value;
  };
  DimValue Dim[3] = {readDim(0), readDim(1), readDim(2)};
  auto printDim = [&](const DimValue &Value) {
    if (Value.Absolute)
      O << Value.Value;
    else if (!Value.Present)
      O << 1;
    else {
      O << getRegisterName(Value.Reg);
      if (Value.Offset)
        O << (Value.Offset > 0 ? "+" : "") << Value.Offset;
    }
  };
  auto configTarget =
      [&](const TileMacroConfigDesc &Config,
          TileMacroTargetKind Kind) -> const TileMacroConfigTargetDesc * {
    for (unsigned T = 0; T != Config.NumTargets; ++T) {
      const auto &Target = TileMacroConfigTargets[Config.FirstTarget + T];
      if (Target.Kind == Kind)
        return &Target;
    }
    return nullptr;
  };
  auto dimForConfig = [&](const TileMacroConfigDesc &Config) -> DimValue {
    if (const auto *Target = configTarget(Config, TileMacroTargetKind::DIM)) {
      unsigned Slot = Target->Slot == TileMacroTargetSlot::LB0   ? 0
                      : Target->Slot == TileMacroTargetSlot::LB1 ? 1
                                                                 : 2;
      return Dim[Slot];
    }
    if (StringRef(Config.Field) == "Col" && DATR) {
      unsigned Layout = DATR->getOperand(0).getImm();
      DimValue Value;
      Value.Present = Value.Absolute = true;
      Value.Value = (Layout == LinxV5Op::ArgFormat::ND2M32 ||
                     Layout == LinxV5Op::ArgFormat::M322ND)
                        ? 32
                    : (Layout == LinxV5Op::ArgFormat::ND2M16 ||
                       Layout == LinxV5Op::ArgFormat::M162ND)
                        ? 16
                        : 8;
      return Value;
    }
    return DimValue();
  };

  unsigned DestinationSize = 0;
  bool DestinationSizeFound = false;
  unsigned LocalCapacitySize = 0;
  bool LocalCapacitySizeFound = false;
  bool HasLocalDestination = false, HasSharedBinding = false;
  const TileMacroConfigDesc *RowConfig = nullptr;
  for (unsigned I = 0; I != Form.NumBindings; ++I) {
    const auto &Binding = TileMacroBindings[Form.FirstBinding + I];
    bool Destination = isLocalDestination(Binding.Kind) ||
                       Binding.Kind == TileMacroBindingKind::SharedDestination;
    HasLocalDestination |=
        Binding.Kind == TileMacroBindingKind::LocalDestination;
    HasSharedBinding |= Binding.Kind == TileMacroBindingKind::SharedSource ||
                        Binding.Kind == TileMacroBindingKind::SharedDestination;
    if (!LocalCapacitySizeFound &&
        (Binding.Kind == TileMacroBindingKind::LocalSource ||
         Binding.Kind == TileMacroBindingKind::LocalDestination) &&
        Members[Binding.FirstMember].Present) {
      LocalCapacitySize = Members[Binding.FirstMember].SizeCode;
      LocalCapacitySizeFound = true;
    }
    if (!DestinationSizeFound && Destination &&
        Members[Binding.FirstMember].Present) {
      DestinationSize = Members[Binding.FirstMember].SizeCode;
      DestinationSizeFound = true;
    }
  }
  StringRef Mnemonic = TileMacroOperations[Form.Operation].Mnemonic;
  bool OrdinaryLocalOutput =
      Form.ShapeKind == TileMacroShapeKind::Rectangular &&
      HasLocalDestination && !HasSharedBinding &&
      (hasOrdinaryTileOutputGeometry(Mnemonic) ||
       (Mnemonic == "TLOAD" &&
        (!DATR || !LinxV5Op::isCubeConversion(
                      DATR->getOperand(0).getImm()))));
  DimValue Col;
  for (unsigned I = 0; I != Form.NumConfigs; ++I) {
    const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
    if (StringRef(Config.Field) == "Row")
      RowConfig = &Config;
    else if (StringRef(Config.Field) == "Col")
      Col = dimForConfig(Config);
  }
  unsigned ElementType = HeaderType;
  for (unsigned I = 0; I != Form.NumConfigs; ++I) {
    const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
    if (StringRef(Config.Field) == "DstDataType" && DATR)
      ElementType = DATR->getOperand(2).getImm();
  }
  unsigned TypeBits = getTileMacroTypeBits(ElementType);
  if (!TypeBits && DATR) {
    unsigned Layout = DATR->getOperand(0).getImm();
    TypeBits = (Layout == LinxV5Op::ArgFormat::ND2M32 ||
                Layout == LinxV5Op::ArgFormat::M322ND)
                   ? 32
               : (Layout == LinxV5Op::ArgFormat::ND2M16 ||
                  Layout == LinxV5Op::ArgFormat::M162ND)
                   ? 16
                   : 8;
  }
  if (OrdinaryLocalOutput && !Dims[2] && DestinationSizeFound && TypeBits) {
    uint64_t CapacityBits = (uint64_t{1} << (DestinationSize + 6)) * 8;
    uint64_t Denominator = uint64_t(32) * TypeBits;
    if (Denominator && CapacityBits % Denominator == 0) {
      uint64_t DefaultCol = CapacityBits / Denominator;
      if (DefaultCol >= 1 && DefaultCol <= 65535) {
        Col.Present = Col.Absolute = true;
        Col.Value = DefaultCol;
      }
    }
  }
  DimValue Row;
  StringRef RowExpression =
      RowConfig && RowConfig->ResolutionExpression
          ? StringRef(RowConfig->ResolutionExpression)
          : StringRef();
  unsigned LayoutCode =
      DATR ? DATR->getOperand(0).getImm() : LinxV5Op::ArgFormat::NORM;
  unsigned ConversionRows =
      (LayoutCode == LinxV5Op::ArgFormat::ND2M32 ||
       LayoutCode == LinxV5Op::ArgFormat::M322ND)
          ? 32
      : (LayoutCode == LinxV5Op::ArgFormat::ND2M16 ||
         LayoutCode == LinxV5Op::ArgFormat::M162ND)
          ? 16
          : 0;
  bool ConversionGeometryProven = false;
  if (ConversionRows && Dim[2].Present && Dim[2].Absolute &&
      Dim[2].Value >= 1 && Dim[2].Value <= 65535) {
    bool CapacityMatches = true;
    if (HasLocalDestination && LocalCapacitySizeFound && TypeBits) {
      uint64_t CapacityBits =
          (uint64_t{1} << (LocalCapacitySize + 6)) * 8;
      CapacityMatches = CapacityBits == uint64_t(ConversionRows) *
                                             uint64_t(Dim[2].Value) * TypeBits;
    }
    if (CapacityMatches) {
      Col = Dim[2];
      ConversionGeometryProven = true;
    }
  } else if (ConversionRows == 32 && LocalCapacitySizeFound && TypeBits) {
    uint64_t CapacityBits =
        (uint64_t{1} << (LocalCapacitySize + 6)) * 8;
    uint64_t Denominator = uint64_t(ConversionRows) * TypeBits;
    if (Denominator && CapacityBits % Denominator == 0) {
      uint64_t PhysicalCol = CapacityBits / Denominator;
      if (PhysicalCol >= 1 && PhysicalCol <= 65535 &&
          (!Dim[2].Present ||
           (Dim[2].Absolute && Dim[2].Value == int64_t(PhysicalCol)))) {
        Col.Present = Col.Absolute = true;
        Col.Value = PhysicalCol;
        ConversionGeometryProven = true;
      }
    }
  }
  bool DirectCubeLayout = LayoutCode == LinxV5Op::ArgFormat::CUBE_M32 ||
                          LayoutCode == LinxV5Op::ArgFormat::CUBE_M16;
  bool LayoutDependentRow =
      RowExpression.startswith("Layout=RowMajor?");
  bool RowMajorCapacityImpossible = false;
  if (ConversionGeometryProven) {
    Row.Present = Row.Absolute = true;
    Row.Value = ConversionRows;
  } else if (DirectCubeLayout) {
    // Direct Local CUBE geometry is explicit: LB1 is ValidRow and LB2 is the
    // physical column count. Capacity-derived Row is only a RowMajor rule.
    Row = Dim[1];
    Col = Dim[2].Present ? Dim[2] : Dim[0];
  } else if (RowExpression == "ValidRow") {
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      if (StringRef(Config.Field) == "ValidRow") {
        Row = dimForConfig(Config);
        break;
      }
    }
  } else if (RowExpression.contains(".TSize/") && DestinationSize &&
             Col.Absolute && Col.Value > 0 && TypeBits) {
    uint64_t Bits = (uint64_t{1} << (DestinationSize + 6)) * 8;
    uint64_t Denominator = uint64_t(Col.Value) * TypeBits;
    if (Denominator && Bits % Denominator == 0) {
      Row.Present = Row.Absolute = true;
      Row.Value = Bits / Denominator;
    } else if (Denominator)
      RowMajorCapacityImpossible = true;
  }
  if (!Row.Present && LayoutDependentRow && RowMajorCapacityImpossible) {
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      if (StringRef(Config.Field) == "ValidRow") {
        Row = dimForConfig(Config);
        break;
      }
    }
  }
  if (!Col.Present && Row.Present && Row.Absolute && Row.Value > 0 &&
      DestinationSizeFound && TypeBits) {
    bool DestinationLayoutDefault = false;
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      DestinationLayoutDefault |=
          StringRef(Config.Field) == "Col" && Config.Default &&
          StringRef(Config.Default) == "DestinationLayout";
    }
    uint64_t CapacityBits = (uint64_t{1} << (DestinationSize + 6)) * 8;
    uint64_t Denominator = uint64_t(Row.Value) * TypeBits;
    if (DestinationLayoutDefault && Denominator &&
        CapacityBits % Denominator == 0) {
      uint64_t PhysicalCol = CapacityBits / Denominator;
      if (PhysicalCol >= 1 && PhysicalCol <= 65535) {
        Col.Present = Col.Absolute = true;
        Col.Value = PhysicalCol;
      }
    }
  }

  // Missing LB0/LB1 can only be reconstructed when the corresponding
  // physical shape is known. Do not manufacture the retired value-one
  // default in an otherwise ambiguous macro.
  for (unsigned I = 0; I != Form.NumConfigs; ++I) {
    const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
    StringRef Field = Config.Field;
    StringRef Default =
        Config.Default ? StringRef(Config.Default) : StringRef();
    if ((Field == "Col" && Form.ShapeKind == TileMacroShapeKind::Rectangular &&
         !Col.Present) ||
        (Field == "ValidCol" && Default == "Col" && !Dims[0] &&
         ((!OrdinaryLocalOutput && !ConversionGeometryProven) ||
          !Col.Present)) ||
        (Field == "ValidRow" && Default == "Row" && !Dims[1] &&
         ((!OrdinaryLocalOutput && !ConversionGeometryProven) ||
          !Row.Present)))
      return false;
  }

  std::string PrintedMnemonic = StringRef(Form.Spelling).str();
  O << PrintedMnemonic;
  O.indent(PrintedMnemonic.size() < TileMacroMnemonicColumn
               ? TileMacroMnemonicColumn - PrintedMnemonic.size()
               : 1);
  O << "<";
  bool FirstConfig = true;
  auto separator = [&]() {
    if (!FirstConfig)
      O << ", ";
    FirstConfig = false;
  };
  if (Form.Encoding) {
    separator();
    O << "Encoding=" << Form.Encoding;
  }
  for (unsigned I = 0; I != Form.NumConfigs; ++I) {
    const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
    StringRef Field = Config.Field;
    if (Config.IsDimension) {
      DimValue Value = Field == "Row" ? Row
                       : Field == "Col" ? Col
                                        : dimForConfig(Config);
      // An omitted valid extent inherits the corresponding physical extent.
      // Preserve that relationship while reconstructing a macro instead of
      // printing the old global value-one default.
      if ((OrdinaryLocalOutput || ConversionGeometryProven) &&
          Field == "ValidCol" && !Dims[0])
        Value = Col;
      else if ((OrdinaryLocalOutput || ConversionGeometryProven) &&
               Field == "ValidRow" && !Dims[1])
        Value = Row;
      bool Print = !Config.Optional;
      if (Field == "Row")
        Print = Row.Present;
      else if (Config.Default) {
        StringRef Default = Config.Default;
        if (Default == "Row")
          Print = !(Value.Absolute && Row.Absolute && Value.Value == Row.Value);
        else if (Default == "Col")
          Print = !(Value.Absolute && Col.Absolute && Value.Value == Col.Value);
        else if (Default == "CubeLayout" && ConversionGeometryProven)
          Print = Value.Present &&
                  !(Value.Absolute &&
                    Value.Value == int64_t(ConversionRows));
        else {
          int64_t DefaultValue = 0;
          if (!Default.getAsInteger(10, DefaultValue))
            Print = Value.Present &&
                    !(Value.Absolute && Value.Value == DefaultValue);
          else if (const auto *Target =
                       configTarget(Config, TileMacroTargetKind::DIM)) {
            unsigned Slot = Target->Slot == TileMacroTargetSlot::LB0   ? 0
                            : Target->Slot == TileMacroTargetSlot::LB1 ? 1
                                                                       : 2;
            Print = Dim[Slot].Present;
          }
        }
      }
      if (!Print)
        continue;
      separator();
      O << Field << "=";
      printDim(Value);
      continue;
    }
    if (configTarget(Config, TileMacroTargetKind::Header)) {
      separator();
      printBstartDataType(MI, 1, STI, O);
      continue;
    }
    if (const auto *Target = configTarget(Config, TileMacroTargetKind::FPATR)) {
      if (!FPATR)
        continue;
      int Index = Target->Slot == TileMacroTargetSlot::PreQuantMode ? 0
                  : Target->Slot == TileMacroTargetSlot::ReluMode   ? 1
                  : Target->Slot == TileMacroTargetSlot::GroupNCode ? 2
                  : Target->Slot == TileMacroTargetSlot::RowMaxEn   ? 3
                  : Target->Slot == TileMacroTargetSlot::GroupMaxEn ? 4
                  : Target->Slot == TileMacroTargetSlot::RowMaxInit ? 5
                  : Target->Slot == TileMacroTargetSlot::MaxAbsEn   ? 6
                  : Target->Slot == TileMacroTargetSlot::TransA     ? 7
                  : Target->Slot == TileMacroTargetSlot::TransB     ? 8
                  : Target->Slot == TileMacroTargetSlot::CScaleEn   ? 9
                                                                    : -1;
      if (Index < 0)
        continue;
      int64_t Value = FPATR->getOperand(Index).getImm();
      if (!Value)
        continue;
      separator();
      O << Field;
      if (Index < 3 || Value != 1)
        O << "=" << Value;
      continue;
    }
    if (configTarget(Config, TileMacroTargetKind::IOT) ||
        configTarget(Config, TileMacroTargetKind::IOS)) {
      if (CommonMask == 0xf && Config.Default &&
          StringRef(Config.Default) == "AllPE")
        continue;
      separator();
      O << getCanonicalPEMaskName(CommonMask);
      continue;
    }
    const auto *Target = configTarget(Config, TileMacroTargetKind::DATR);
    if (!Target || !DATR)
      continue;
    bool Print = !Config.Optional;
    switch (Target->Slot) {
    case TileMacroTargetSlot::Layout:
      Print |= DATR->getOperand(0).getImm() != 0;
      break;
    case TileMacroTargetSlot::DataType:
      Print |= DATR->getOperand(2).getImm() != LinxV5Op::DataType::EMPTY_DataType &&
               (DATR->getOperand(2).getImm() != HeaderType ||
                Field == "DstDataType");
      break;
    case TileMacroTargetSlot::PadValueOrByteId:
      if (Field == "CCTRL")
        Print = true;
      else
        Print |= DATR->getOperand(3).getImm() != LinxV5Op::PadValue::Null ||
                 DATR->getOperand(7).getImm() != 0;
      break;
    case TileMacroTargetSlot::CMode:
      Print |= DATR->getOperand(4).getImm() != LinxV5Op::CmpMode::EQ;
      break;
    case TileMacroTargetSlot::RMode:
      Print |= DATR->getOperand(5).getImm() != LinxV5Op::RMode::RNONE;
      break;
    case TileMacroTargetSlot::Sat:
      Print |= DATR->getOperand(6).getImm() != LinxV5Op::Sat::NOSAT;
      break;
    case TileMacroTargetSlot::Canonicalize:
      Print |= DATR->getOperand(1).getImm() != LinxV5Op::Canon::NORMAL_CANON;
      break;
    case TileMacroTargetSlot::PredInv:
    case TileMacroTargetSlot::ZeroMask:
      Print = true;
      break;
    default:
      break;
    }
    if (!Print)
      continue;
    separator();
    switch (Target->Slot) {
    case TileMacroTargetSlot::PredInv:
    case TileMacroTargetSlot::ZeroMask:
      O << Field << "=" << (DATR->getNumOperands() == 10
          ? DATR->getOperand(Target->Slot == TileMacroTargetSlot::PredInv ? 8 : 9).getImm()
          : 0);
      break;
    case TileMacroTargetSlot::Layout:
      printBArgFormat(DATR, 0, STI, O);
      break;
    case TileMacroTargetSlot::DataType:
      printBstartDataType(DATR, 2, STI, O);
      break;
    case TileMacroTargetSlot::PadValueOrByteId:
      if (Field == "CCTRL") {
        static const char *Names[] = {"None", "RawAccumulator",
                                     "InternalAccHint",
                                     "RawAccumulatorInternalAccHint"};
        O << "CCTRL=" << Names[DATR->getOperand(3).getImm() & 3];
      } else if (Field == "PadValueOrByteId" && DATR->getOperand(7).getImm() != 0)
        printByteID(DATR, 7, STI, O);
      else
        printPadValue(DATR, 3, STI, O);
      break;
    case TileMacroTargetSlot::CMode:
      if (StringRef(Form.Spelling).startswith("TSTORE.ATOMIC_")) {
        static const char *Names[] = {"ADD", "MIN", "MAX", "AND",
                                      "OR", "XOR", "INC", "DEC"};
        O << "CMode=" << Names[DATR->getOperand(4).getImm() & 7];
      } else
        printCmpMode(DATR, 4, STI, O);
      break;
    case TileMacroTargetSlot::RMode:
      printRMode(DATR, 5, STI, O);
      break;
    case TileMacroTargetSlot::Sat:
      printSat(DATR, 6, STI, O);
      break;
    case TileMacroTargetSlot::Canonicalize:
      printCanon(DATR, 1, STI, O);
      break;
    default:
      break;
    }
  }
  O << ">";

  auto printSize = [&](unsigned SizeCode) {
    MCInst Size;
    Size.addOperand(MCOperand::createImm(SizeCode));
    printTileSizeWithBracket(&Size, 0, STI, O);
  };
  auto printTile = [&](MCRegister Reg, bool Destination, unsigned SizeCode) {
    if (Destination)
      O << "->";
    StringRef Name = getRegisterName(Reg);
    O << char(std::toupper(static_cast<unsigned char>(Name.front())))
      << Name.drop_front();
    if (Destination)
      printSize(SizeCode);
  };
  for (unsigned I = 0; I != Form.NumBindings; ++I) {
    const auto &Binding = TileMacroBindings[Form.FirstBinding + I];
    if (Binding.Kind == TileMacroBindingKind::GPRListSource) {
      bool Any = false;
      for (unsigned M = 0; M != Binding.NumMembers; ++M)
        Any |= Members[Binding.FirstMember + M].Present;
      if (!Any)
        continue;
      O << ", [";
      bool First = true;
      for (unsigned M = 0; M != Binding.NumMembers; ++M) {
        const auto &Value = Members[Binding.FirstMember + M];
        if (!Value.Present)
          continue;
        if (!First)
          O << ", ";
        First = false;
        StringRef Label = getTileMacroGPRListLabel(Binding, M);
        if (!Label.empty())
          O << Label << "=";
        O << getRegisterName(Value.Reg);
      }
      O << "]";
      continue;
    }
    bool Group = Binding.NumMembers > 1;
    if (Group)
      O << ", [";
    for (unsigned M = 0; M != Binding.NumMembers; ++M) {
      const BoundValue &Value = Members[Binding.FirstMember + M];
      if (!Value.Present)
        continue;
      if (!Group || M)
        O << ", ";
      switch (Binding.Kind) {
      case TileMacroBindingKind::LocalSource:
        printTile(Value.Reg, false, 0);
        break;
      case TileMacroBindingKind::LocalParentSource:
        break;
      case TileMacroBindingKind::LocalDestination:
        printTile(Value.Reg, true, Value.SizeCode);
        break;
      case TileMacroBindingKind::PredicateTileSource:
        printTile(Value.Reg, false, 0);
        break;
      case TileMacroBindingKind::PredicateTileDestination:
        printTile(Value.Reg, true, Value.SizeCode);
        break;
      case TileMacroBindingKind::PredicateCellSource:
        printTile(Value.Reg, false, 0);
        break;
      case TileMacroBindingKind::PredicateCellDestination:
        printTile(Value.Reg, true, Value.SizeCode);
        break;
      case TileMacroBindingKind::SharedSource:
        O << "S" << Value.SharedID;
        if (Value.SharedReuse)
          O << ".reuse";
        break;
      case TileMacroBindingKind::SharedDestination:
        O << "->S" << Value.SharedID;
        printSize(Value.SizeCode);
        break;
      case TileMacroBindingKind::GPRSource: {
        StringRef Label = getTileMacroGPRLabel(Binding);
        if (!Label.empty())
          O << Label << "=";
        O << getRegisterName(Value.Reg);
        break;
      }
      case TileMacroBindingKind::GPRDestination: {
        O << "->";
        StringRef Label = getTileMacroGPRLabel(Binding);
        if (!Label.empty())
          O << Label << "=";
        O << getRegisterName(Value.Reg);
        break;
      }
      case TileMacroBindingKind::GPRListSource:
        break;
      }
      if (Value.Subview.Present) {
        O << "[base=" << getRegisterName(Value.Subview.Base)
          << ", offset=" << Value.Subview.Offset;
        // Multi-cell views (PTO-ISA ADR-0098 SubviewSizeCode 2..12) cannot be
        // spelled by the historical single-cell annotation; make the size
        // explicit so the macro round-trips.
        if (Value.Subview.SizeCode != 1)
          O << ", size=" << Value.Subview.SizeCode;
        O << "]";
      }
      if (Value.Assemble.Present) {
        if (Binding.Kind == TileMacroBindingKind::LocalParentSource)
          O << "[parent=" << getRegisterName(Value.Reg) << ", base=";
        else
          O << "[base=";
        O << getRegisterName(Value.Assemble.Base)
          << ", offset=" << Value.Assemble.Offset;
        // Keep the historical spelling for the ordinary INIT_LAST writer, but
        // make non-trivial generation phases explicit so INIT/MIDDLE/LAST
        // cannot be mistaken for a plain destination range.
        if (Value.Assemble.WriterSize != 1 ||
            Value.Assemble.Init != 1 || Value.Assemble.Last != 1) {
          O << ", assemble=";
          if (Value.Assemble.Init)
            O << (Value.Assemble.Last ? "init_last" : "init");
          else
            O << (Value.Assemble.Last ? "last" : "middle");
          O << ", writer=" << Value.Assemble.WriterSize;
        }
        O << "]";
      }
    }
    if (Group)
      O << "]";
  }
  return true;
}
